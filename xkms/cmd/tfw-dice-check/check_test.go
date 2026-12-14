package main

import (
	"bytes"
	"encoding/hex"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

// testdata/host-report.log is the report src/tz/tfm/ns/dice_report.c wrote
// over the real partition on host (test_dice_partition with
// TFW_NS_REPORT_OUT; make tfm-dice-host-check writes a fresh one).
const vector = "testdata/host-report.log"

func readVector(t *testing.T) []byte {
	t.Helper()
	b, err := os.ReadFile(vector)
	require.NoError(t, err)
	return b
}

// replaceLine swaps the value of the report line key.
func replaceLine(log []byte, key string, val []byte) []byte {
	var out []string
	for _, l := range strings.Split(string(log), "\n") {
		if strings.HasPrefix(l, linePrefix+key+" ") {
			l = linePrefix + key + " " + hex.EncodeToString(val) + "\r"
		}
		out = append(out, l)
	}
	return []byte(strings.Join(out, "\n"))
}

func TestTheHostReportChecks(t *testing.T) {
	r, err := Parse(readVector(t))
	require.NoError(t, err)
	assert.Equal(t, []byte("tfw-ns-608-alias-cert-nonce-0001"), r.Nonce)
	ev, err := Check(r, TierSoftware)
	require.NoError(t, err)
	assert.True(t, ev.Flags.NotSecure, "the partition starts at the software tier")
	assert.NotEmpty(t, ev.Ueid)
	require.NotNil(t, ev.Claims)
	assert.Equal(t, r.Nonce, ev.Claims.Nonce)
}

func TestAHardwareTierRefusesNotSecure(t *testing.T) {
	r, err := Parse(readVector(t))
	require.NoError(t, err)
	_, err = Check(r, TierHardware)
	require.Error(t, err)
	assert.Contains(t, err.Error(), "dice")
}

func TestAnUnknownTierIsRefused(t *testing.T) {
	r, err := Parse(readVector(t))
	require.NoError(t, err)
	_, err = Check(r, Tier("tpm"))
	require.ErrorContains(t, err, "not software or hardware")
}

func TestAnotherNonceIsRefused(t *testing.T) {
	log := replaceLine(readVector(t), "nonce", bytes.Repeat([]byte{0x31}, 32))
	r, err := Parse(log)
	require.NoError(t, err)
	_, err = Check(r, TierSoftware)
	require.ErrorContains(t, err, "dice")
}

func TestAnotherDeviceIDKeyDidNotSign(t *testing.T) {
	r, err := Parse(readVector(t))
	require.NoError(t, err)
	// The alias point is a valid P-256 point that did not sign the leaf.
	r.DeviceIDPub = r.AliasPub
	_, err = Check(r, TierSoftware)
	require.ErrorContains(t, err, "did not sign")
}

func TestADeviceIDPointOffTheCurveIsRefused(t *testing.T) {
	r, err := Parse(readVector(t))
	require.NoError(t, err)
	r.DeviceIDPub = bytes.Repeat([]byte{0x01}, 64)
	_, err = Check(r, TierSoftware)
	require.ErrorContains(t, err, "deviceid-pub")
}

func TestACertificateForAnotherAliasKeyIsRefused(t *testing.T) {
	r, err := Parse(readVector(t))
	require.NoError(t, err)
	r.AliasPub = r.DeviceIDPub
	_, err = Check(r, TierSoftware)
	require.ErrorContains(t, err, "not for the alias key")
}

func TestATamperedCertificateIsRefused(t *testing.T) {
	r, err := Parse(readVector(t))
	require.NoError(t, err)
	// The last byte of the TBS's last extension: the DER still parses.
	tbsEnd := len(r.Cert) - 80
	r.Cert[tbsEnd] ^= 0x01
	_, err = Check(r, TierSoftware)
	require.Error(t, err)
}

func TestACertificateThatDoesNotParseIsRefused(t *testing.T) {
	r, err := Parse(readVector(t))
	require.NoError(t, err)
	r.Cert = r.Cert[:len(r.Cert)/2]
	_, err = Check(r, TierSoftware)
	require.ErrorContains(t, err, "alias certificate")
}

func TestParseRefusals(t *testing.T) {
	good := string(readVector(t))
	cases := map[string]struct {
		log  string
		want string
	}{
		"fail line":     {linePrefix + "nonce " + strings.Repeat("00", 32) + "\r\n" + linePrefix + "FAIL deviceid-pub 17\r\n", "failed: deviceid-pub 17"},
		"no ok":         {strings.Replace(good, linePrefix+"ok", "", 1), "no ok line"},
		"line after ok": {good + linePrefix + "nonce 00\r\n", "after ok"},
		"twice":         {linePrefix + "alias-cert 30\r\n" + good, "alias-cert twice"},
		"unknown":       {linePrefix + "tier 01\r\n" + good, "unknown line"},
		"bad hex":       {strings.Replace(good, linePrefix+"alias-pub ", linePrefix+"alias-pub zz", 1), "alias-pub"},
		"short nonce":   {string(replaceLine([]byte(good), "nonce", []byte{1, 2})), "nonce is 2 bytes"},
		"empty cert":    {string(replaceLine([]byte(good), "alias-cert", nil)), "alias-cert is 0 bytes"},
		"missing":       {linePrefix + "ok\r\n", "no nonce line"},
	}
	for name, c := range cases {
		t.Run(name, func(t *testing.T) {
			_, err := Parse([]byte(c.log))
			require.ErrorIs(t, err, errReport)
			assert.Contains(t, err.Error(), c.want)
		})
	}
}

// The report is read wherever it sits in the UART log: TF-M's own lines and
// a prefix before the marker do not disturb it.
func TestParseSkipsOtherLines(t *testing.T) {
	log := "[INF] Booting TF-M v2.3.1\r\n\x1b[0mtfw-ns: up\r\n" + string(readVector(t)) + "tfw-ns: done\r\n"
	r, err := Parse([]byte(log))
	require.NoError(t, err)
	_, err = Check(r, TierSoftware)
	require.NoError(t, err)
}

func TestRun(t *testing.T) {
	dir := t.TempDir()
	bad := filepath.Join(dir, "bad.log")
	require.NoError(t, os.WriteFile(bad, []byte(linePrefix+"FAIL alias-cert 18\r\n"), 0o600))

	cases := []struct {
		name string
		args []string
		rc   int
		out  string
		err  string
	}{
		{"green", []string{vector}, 0, "tfw-dice-check: green", ""},
		{"hardware tier", []string{"-tier", "hardware", vector}, 1, "", "dice"},
		{"bad tier", []string{"-tier", "tpm", vector}, 2, "", "not software or hardware"},
		{"no log", nil, 2, "", "usage"},
		{"bad flag", []string{"-x", vector}, 2, "", "flag provided but not defined"},
		{"missing log", []string{filepath.Join(dir, "none.log")}, 1, "", "no such file"},
		{"fail report", []string{bad}, 1, "", "failed: alias-cert 18"},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			var out, errb bytes.Buffer
			assert.Equal(t, c.rc, run(c.args, &out, &errb))
			assert.Contains(t, out.String(), c.out)
			assert.Contains(t, errb.String(), c.err)
		})
	}
}
