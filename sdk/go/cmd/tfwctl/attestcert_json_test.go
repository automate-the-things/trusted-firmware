// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"bytes"
	"encoding/hex"
	"encoding/json"
	"os"
	"regexp"
	"strconv"
	"testing"

	"github.com/stretchr/testify/require"

	"github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/internal/vectors"
)

// claimsVector returns the bytes of `#define <name> "..." "..."` in
// testdata/uccs_vectors.h, which pins the claims sets src/caps writes.
func claimsVector(t *testing.T, name string) []byte {
	t.Helper()
	src, err := os.ReadFile("../../../../testdata/uccs_vectors.h")
	require.NoError(t, err)
	def := regexp.MustCompile(`(?m)^#define ` + name + ` (?:.*\\\n)*.*$`).Find(src)
	require.NotNil(t, def, "no #define %s", name)
	var out []byte
	for _, lit := range regexp.MustCompile(`"(?:[^"\\]|\\.)*"`).FindAll(def, -1) {
		text, err := strconv.Unquote(string(lit))
		require.NoError(t, err, "%s", lit)
		out = append(out, text...)
	}
	require.NotEmpty(t, out, "%s holds no bytes", name)
	return out
}

// swapOnce returns set with its one occurrence of from replaced by to.
func swapOnce(t *testing.T, set []byte, from, to string) []byte {
	t.Helper()
	require.Equal(t, 1, bytes.Count(set, []byte(from)), "%x in the claims set", from)
	return bytes.Replace(set, []byte(from), []byte(to), 1)
}

// attestCertJSON returns the keys attest-cert --json prints for cert.
func attestCertJSON(t *testing.T, cert []byte) map[string]any {
	t.Helper()
	got, err := runVerb(t, &benchDevice{cert: cert}, true, "attest-cert", nonce32)
	require.NoError(t, err)
	var out map[string]any
	require.NoError(t, json.Unmarshal([]byte(got), &out), "%q", got)
	return out
}

// A version-3 certificate from an image that links no application has no
// evidence of one: the JSON form prints the certificate and leaves the key out.
func TestAttestCertJSONLeavesOutTheEvidenceOfNoApplication(t *testing.T) {
	for _, name := range []string{"TFWV_UCCS_V3_FW", "TFWV_UCCS_V3_FW_HSM"} {
		t.Run(name, func(t *testing.T) {
			cert := aliasCertWith(claimsVector(t, name))
			require.Equal(t, map[string]any{
				"certificate": hex.EncodeToString(cert), "len": float64(len(cert)),
			}, attestCertJSON(t, cert))
		})
	}
}

// A version-3 certificate with an "app" layer names that layer's digest.
func TestAttestCertJSONNamesTheVersion3ApplicationLayer(t *testing.T) {
	cert := aliasCertWith(claimsVector(t, "TFWV_UCCS_V3_FW_APP"))
	require.Equal(t, map[string]any{
		"certificate": hex.EncodeToString(cert), "len": float64(len(cert)),
		"app_evidence": hex.EncodeToString(claimsVector(t, "TFWV_UCCS_APPHASH")),
	}, attestCertJSON(t, cert))
}

// Only a well-formed version-3 set without an application leaves the key out.
// Any other set with no evidence to read ends the command and prints nothing.
func TestAttestCertJSONRefusesASetWithNoReadableEvidence(t *testing.T) {
	fw := claimsVector(t, "TFWV_UCCS_V3_FW")
	legacy := []byte(vectors.AppEvWithUccs)
	for name, set := range map[string][]byte{
		"version 3 cut short":            fw[:len(fw)-1],
		"version 3 with a trailing byte": append(bytes.Clone(fw), 0),
		"version 3 of another maker":     swapOnce(t, fw, "\x19\x72\xC1", "\x19\x72\xC2"),
		"version 3 without fw":           swapOnce(t, fw, "\x62fw", "\x62fx"),
		"version 1 without measurements": swapOnce(t, legacy, "\x19\x01\x11", "\x19\x01\x12"),
		"version 1 cut short":            legacy[:len(legacy)-1],
	} {
		t.Run(name, func(t *testing.T) {
			got, err := runVerb(t, &benchDevice{cert: aliasCertWith(set)}, true, "attest-cert", nonce32)
			var refused *tfw.EvidenceError
			require.ErrorAs(t, err, &refused)
			require.Empty(t, got)
		})
	}
}
