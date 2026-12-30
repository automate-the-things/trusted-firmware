// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package tfw

import (
	"bytes"
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/sha256"
	"math/big"
	"os"
	"path/filepath"
	"testing"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

// The ATTEST response is a public surface (row #1547, docs/public-surface-stability/):
// a verifier holding evidence from one release reads it with the SDK of the
// next. testdata/attest/ keeps ATTEST responses recorded from tfwsim, each
// file named with the release it was recorded at:
//
//	<version>-soft-root.pages  the page payloads tfwsim-auto answered, in
//	                           order: [page][total][body], page 0 to the
//	                           nonce 0x44 x16, then pages 1..3
//	<version>-soft-root.pub    the DeviceID public key, an uncompressed P-256
//	                           point, from ATTEST_CERT on the same device
//
// The recording is tfwsim-auto with --no-element and the UDS of
// softroot_tfwsim_test.go (softUDS). The test replays the pages through
// Device.Attest, the SDK's reader, and checks every field of the evidence
// (include/tfw/protocol.h):
//
//	[Version:1][Nonce:16][DeviceID:16][FWHash:32][BootCount:4]
//	[UptimeMs:4][AlgID:1][Signature:64][Reserved:26]
//
// against the literals below, and the signature, ES256 over the SHA-256 of
// everything before AlgID, under the recorded key.

const (
	goldenEvVersion   = 0
	goldenEvNonce     = 1
	goldenEvDeviceID  = 17
	goldenEvFWHash    = 33
	goldenEvBootCount = 65
	goldenEvUptime    = 69
	goldenEvAlg       = 73
	goldenEvSig       = 74
	goldenEvReserved  = 138
)

type attestGolden struct {
	name      string // file stem under testdata/attest
	nonce     []byte
	version   byte
	deviceID  []byte
	fwHash    []byte
	bootCount []byte // as on the wire
	uptime    []byte // as on the wire
	alg       byte
}

var attestGoldens = []attestGolden{
	{
		name:      "v0.4.0-alpha-soft-root",
		nonce:     bytes.Repeat([]byte{0x44}, AttestNonceLen),
		version:   1,
		deviceID:  make([]byte, 16),
		fwHash:    make([]byte, 32),
		bootCount: []byte{0x00, 0x00, 0x00, 0x00},
		uptime:    []byte{0x0a, 0x00, 0x00, 0x00},
		alg:       0x11, // TFW_ALG_ECDSA_P256_SHA256_SOFT
	},
}

// replayLink answers each ATTEST request with the next recorded page.
type replayLink struct {
	pages [][]byte
	rx    bytes.Buffer
}

func (l *replayLink) Write(p []byte) (int, error) {
	f, _, err := Decode(p)
	if err != nil {
		return 0, err
	}
	if len(l.pages) == 0 {
		resp, _ := EncodeResponse(f.Seq, f.Cmd(), StatusErrRange, nil)
		l.rx.Write(resp)
		return len(p), nil
	}
	resp, err := EncodeResponse(f.Seq, f.Cmd(), StatusOK, l.pages[0])
	if err != nil {
		return 0, err
	}
	l.pages = l.pages[1:]
	l.rx.Write(resp)
	return len(p), nil
}

func (l *replayLink) Read(p []byte) (int, error) { return l.rx.Read(p) }

// splitPages cuts the recording at each page: two header bytes, then the
// page's share of the total the header names.
func splitPages(t *testing.T, rec []byte) [][]byte {
	t.Helper()
	var pages [][]byte
	for page := 0; len(rec) > 0; page++ {
		require.GreaterOrEqual(t, len(rec), 2, "page %d has no header", page)
		n := 2 + min(attestPage, int(rec[1])-page*attestPage)
		require.Positive(t, n-2, "page %d is past the total", page)
		require.GreaterOrEqual(t, len(rec), n, "page %d is short", page)
		pages = append(pages, rec[:n])
		rec = rec[n:]
	}
	return pages
}

func readAttestGolden(t *testing.T, g attestGolden) (rec []byte, pub *ecdsa.PublicKey) {
	t.Helper()
	dir := filepath.Join("testdata", "attest")
	rec, err := os.ReadFile(filepath.Join(dir, g.name+".pages"))
	require.NoError(t, err)
	raw, err := os.ReadFile(filepath.Join(dir, g.name+".pub"))
	require.NoError(t, err)
	pub, err = ecdsa.ParseUncompressedPublicKey(elliptic.P256(), raw)
	require.NoError(t, err, "%s.pub is not an uncompressed P-256 point", g.name)
	return rec, pub
}

func replayAttest(t *testing.T, g attestGolden, rec []byte) []byte {
	t.Helper()
	ev, err := New(&replayLink{pages: splitPages(t, rec)}).Attest(context.Background(), g.nonce)
	require.NoError(t, err, g.name)
	require.Len(t, ev, EvidenceLen, g.name)
	return ev
}

func evidenceVerifies(pub *ecdsa.PublicKey, ev []byte) bool {
	digest := sha256.Sum256(ev[:goldenEvAlg])
	r := new(big.Int).SetBytes(ev[goldenEvSig : goldenEvSig+32])
	s := new(big.Int).SetBytes(ev[goldenEvSig+32 : goldenEvSig+64])
	return ecdsa.Verify(pub, digest[:], r, s)
}

func TestAttestGoldenResponsesReadToTheirStatedFields(t *testing.T) {
	for _, g := range attestGoldens {
		rec, pub := readAttestGolden(t, g)
		ev := replayAttest(t, g, rec)

		assert.Equal(t, g.version, ev[goldenEvVersion], "%s: version", g.name)
		assert.Equal(t, g.nonce, ev[goldenEvNonce:goldenEvDeviceID], "%s: nonce", g.name)
		assert.Equal(t, g.deviceID, ev[goldenEvDeviceID:goldenEvFWHash], "%s: device id", g.name)
		assert.Equal(t, g.fwHash, ev[goldenEvFWHash:goldenEvBootCount], "%s: firmware hash", g.name)
		assert.Equal(t, g.bootCount, ev[goldenEvBootCount:goldenEvUptime], "%s: boot count", g.name)
		assert.Equal(t, g.uptime, ev[goldenEvUptime:goldenEvAlg], "%s: uptime", g.name)
		assert.Equal(t, g.alg, ev[goldenEvAlg], "%s: alg id", g.name)
		assert.Equal(t, make([]byte, EvidenceLen-goldenEvReserved), ev[goldenEvReserved:], "%s: reserved", g.name)
		assert.True(t, evidenceVerifies(pub, ev), "%s: the signature does not verify under the recorded key", g.name)
	}
}

// One changed byte in a signed field, anywhere in Version..UptimeMs, and the
// evidence no longer verifies; the bytes after are the signature itself and
// the fields the first test pins.
func TestAttestGoldenOneChangedSignedByteFailsVerification(t *testing.T) {
	for _, g := range attestGoldens {
		rec, pub := readAttestGolden(t, g)
		for at := range goldenEvAlg {
			// Evidence byte at sits in page at/48, after that page's header.
			i := (at/attestPage)*(attestPage+2) + 2 + at%attestPage
			changed := bytes.Clone(rec)
			changed[i] ^= 0x01
			ev := replayAttest(t, g, changed)
			require.NotEqual(t, ev[at], replayAttest(t, g, rec)[at], "%s: byte %d not mapped", g.name, at)
			assert.False(t, evidenceVerifies(pub, ev), "%s: evidence byte %d changed and still verifies", g.name, at)
		}
	}
}
