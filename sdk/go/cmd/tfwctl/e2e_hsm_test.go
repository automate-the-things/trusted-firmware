// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

//go:build tfwsim

package main

import (
	"bytes"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"io"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"

	"github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/tfwsim"
)

// The HSM channel's verbs against the element-tier simulator, the one build
// with the channel (mk/host.mk). It starts with no policy set held and an
// empty A6 record: the verbs that need a set are refused as the firmware
// refuses them, and the ones that do not answer the engine's state.

func cliHSMState(t *testing.T, dev *tfw.Device, verb string, args ...string) hsmStateJSON {
	t.Helper()
	var st hsmStateJSON
	cliJSON(t, dev, &st, verb, args...)
	return st
}

func TestSimHSMHeartbeatAnswersTheEngineState(t *testing.T) {
	dev := tfwsim.StartElement(t)
	st := cliHSMState(t, dev, "hsm-heartbeat")
	assert.False(t, st.SetHeld, "a fresh engine holds no set: %+v", st)
	assert.Equal(t, st.Flags&tfw.HSMSetHeld != 0, st.SetHeld)

	var out bytes.Buffer
	require.NoError(t, run(context.Background(), dev, "hsm-heartbeat", nil, false, &out))
	assert.Contains(t, out.String(), "flags    0x")
	assert.Contains(t, out.String(), "refused  ")
}

func TestSimHSMReportTakesS4AndS5AndRefusesAnyOtherSignal(t *testing.T) {
	dev := tfwsim.StartElement(t)
	cliHSMState(t, dev, "hsm-report", "ima")
	cliHSMState(t, dev, "hsm-report", "hotplug")
	// Any other signal is the SDK's refusal: nothing is sent.
	require.Error(t, run(context.Background(), dev, "hsm-report", []string{"9"}, false, io.Discard))
	cliHSMState(t, dev, "hsm-heartbeat")
}

func TestSimHSMVerdictTakesClearAndCompromisedAndRefusesAnyOther(t *testing.T) {
	dev := tfwsim.StartElement(t)
	cliHSMState(t, dev, "hsm-verdict", "clear")
	cliHSMState(t, dev, "hsm-verdict", "compromised")
	require.Error(t, run(context.Background(), dev, "hsm-verdict", []string{"2"}, false, io.Discard))
}

func TestSimHSMSelectWithNoSetHeldIsRange(t *testing.T) {
	dev := tfwsim.StartElement(t)
	assert.Equal(t, tfw.StatusErrRange, cliStatus(t, dev, "hsm-select", "0"))
}

func TestSimHSMLoadOfAnUnsignedEnvelopeIsRefused(t *testing.T) {
	dev := tfwsim.StartElement(t)
	before := cliHSMState(t, dev, "hsm-heartbeat")

	env := filepath.Join(t.TempDir(), "envelope.cbor")
	require.NoError(t, os.WriteFile(env, bytes.Repeat([]byte{0xA5}, 2*tfw.HSMLoadChunk+7), 0o600))
	st := cliStatus(t, dev, "hsm-load", env)
	assert.NotEqual(t, tfw.StatusOK, st)

	after := cliHSMState(t, dev, "hsm-heartbeat")
	assert.False(t, after.SetHeld, "a refused envelope is not held: %+v", after)
	assert.Greater(t, after.Refused, before.Refused, "the refusal is counted")
}

func TestSimHSMRecordOfTheEmptyRecord(t *testing.T) {
	dev := tfwsim.StartElement(t)
	assert.Equal(t, tfw.StatusErrRange, cliStatus(t, dev, "hsm-record", "0"))

	var r hsmRecordJSON
	cliJSON(t, dev, &r, "hsm-records")
	assert.Equal(t, hsmRecordJSON{Entries: []hsmEntryJSON{}}, r)

	var out bytes.Buffer
	require.NoError(t, run(context.Background(), dev, "hsm-records", nil, false, &out))
	assert.Equal(t, "count 0, dropped 0\n", out.String())
}

// recordDigest is the Detached Submodule Digest of the record the device holds
// now, [-16, SHA-256(Detached EAT Bundle claims)], built here from the entries
// HSM_RECORD_READ answers and from nothing the certificate says, and the number
// of entries it covers.
func recordDigest(t *testing.T, dev *tfw.Device) ([]byte, int) {
	t.Helper()
	entries, err := dev.HSMRecordReadAll(context.Background())
	require.NoError(t, err)

	head := func(b []byte, major byte, v uint64) []byte {
		switch {
		case v < 24:
			return append(b, major<<5|byte(v))
		case v <= 0xFF:
			return append(b, major<<5|24, byte(v))
		case v <= 0xFFFF:
			return append(b, major<<5|25, byte(v>>8), byte(v))
		default:
			return append(b, major<<5|26, byte(v>>24), byte(v>>16), byte(v>>8), byte(v))
		}
	}
	var count, dropped uint64
	if len(entries) > 0 {
		count, dropped = uint64(entries[0].Count), uint64(entries[0].Dropped)
	}
	// {-71765: {1: count, 2: dropped, 3: [{1: at, 2: kind, 3: what, 4: result}]}}
	b := []byte{0xA1, 0x3A, 0x00, 0x01, 0x18, 0x54, 0xA3, 0x01}
	b = head(b, 0, count)
	b = head(append(b, 0x02), 0, dropped)
	b = head(append(b, 0x03), 4, uint64(len(entries)))
	for _, e := range entries {
		b = head(append(b, 0xA4, 0x01), 0, uint64(e.At))
		b = head(append(b, 0x02), 0, uint64(e.Kind))
		b = head(append(b, 0x03), 0, uint64(e.What))
		b = head(append(b, 0x04), 0, uint64(e.Result))
	}
	sum := sha256.Sum256(b)
	return append([]byte{0x82, 0x2F, 0x58, 0x20}, sum[:]...), len(entries)
}

// The alias certificate's claims set names the record the device holds when it
// mints: the digest is the one of the record read off the wire, and a signal
// that grows the record changes it. The simulator built with the version-1
// claims set (TFWSIM_ALIAS_TMPL=v1) must carry no digest at all; a board this
// row is selected for has the record, so there a missing digest fails. The
// certificate is read in attest-cert's text form: --json exits 1 on a version-3
// one from an image without an application, which has no app_evidence to print.
func TestFirmwareAliasCarriesTheRecordDigest(t *testing.T) {
	p := certServing(t)
	mint := func(seed byte) ([]byte, bool) {
		t.Helper()
		var out bytes.Buffer
		require.NoError(t, run(context.Background(), p.serial, "attest-cert",
			[]string{hex.EncodeToString(aliasNonce(seed))}, false, &out))
		der, err := hex.DecodeString(strings.TrimSpace(out.String()))
		require.NoError(t, err)
		uccs, err := tfw.AliasUCCS(der)
		require.NoError(t, err)
		digest, ok, err := tfw.SecurityEventDigest(uccs)
		require.NoError(t, err)
		return digest, ok
	}

	first, ok := mint(0x10)
	if !p.board && os.Getenv("TFWSIM_ALIAS_TMPL") == "v1" {
		require.False(t, ok, "a version-1 claims set carries a record digest: %x", first)
		return
	}
	require.True(t, ok, "the claims set carries no record digest")
	want, before := recordDigest(t, p.serial)
	assert.Equal(t, want, first, "the digest of the record as it stood")

	cliHSMState(t, p.serial, "hsm-report", "ima")

	second, ok := mint(0x50)
	require.True(t, ok, "the second claims set carries no record digest")
	want, after := recordDigest(t, p.serial)
	require.Greater(t, after, before, "the signal is in the record")
	assert.Equal(t, want, second, "the digest of the grown record")
	assert.NotEqual(t, first, second)
}
