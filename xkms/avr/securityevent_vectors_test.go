// Copyright (c) 2026 Jeremy Hahn
// Copyright (c) 2026 Automate The Things, LLC
//
// This file is part of go-xkms.
//
// go-xkms is dual-licensed:
//
// 1. GNU Affero General Public License v3.0 (AGPL-3.0)
//    See LICENSE file or visit https://www.gnu.org/licenses/agpl-3.0.html
//
// 2. Commercial License
//    Contact licensing@automatethethings.com for commercial licensing options.

package avr

// The A6 security-event Claims-Set and its Detached Submodule Digest, frozen.
//
// Mirrored from trusted-firmware's test/unit/test_hsm_digest.c, where the
// device's encoder (src/core/hsm_digest.c) is pinned to these same bytes.
// Here they are checked against go-xkms's own securityevent.Encode and
// DetachedDigest, so the device and the verifier agree byte for byte. A
// failure is a format break between the device and go-xkms, not a test to
// update: change neither side's vectors without changing both encoders.

import (
	"encoding/hex"
	"testing"

	"github.com/jeremyhahn/go-xkms/pkg/attestation/securityevent"
	"github.com/stretchr/testify/require"
)

// Record kinds, as src/core/hsm_record.h numbers them.
const (
	seKindSignal   uint8 = 1
	seKindDecision uint8 = 2
	seKindAction   uint8 = 3
)

// seHeadLen is the length of a one-entry Claims-Set up to its first entry:
// {-71765: {1: count, 2: dropped, 3: [...]}}, with count 1 and dropped 0.
const seHeadLen = 13

func seHex(t *testing.T, s string) []byte {
	t.Helper()
	b, err := hex.DecodeString(s)
	require.NoError(t, err)
	return b
}

func seEncode(t *testing.T, r securityevent.Record) []byte {
	t.Helper()
	got, err := securityevent.Encode(r)
	require.NoError(t, err)
	return got
}

// test_an_empty_record_encodes_as_the_go_xkms_claims_set
func TestSecurityEventEmptyRecordMatchesC(t *testing.T) {
	want := seHex(t, "a13a00011854a3010002000380")
	got := seEncode(t, securityevent.Record{})
	require.Len(t, got, 13)
	require.Equal(t, want, got)
}

// test_one_entry_encodes_every_field
func TestSecurityEventOneEntryMatchesC(t *testing.T) {
	want := seHex(t, "a13a00011854a3010102000381a4011a01020304020303020405")
	got := seEncode(t, securityevent.Record{
		Count: 1,
		Entries: []securityevent.Entry{
			{At: 0x01020304, Kind: seKindAction, What: 2, Result: 5},
		},
	})
	require.Len(t, got, 26)
	require.Equal(t, want, got)
}

// test_values_take_their_shortest_form
func TestSecurityEventShortestFormMatchesC(t *testing.T) {
	for _, tc := range []struct {
		at   uint32
		want string
	}{
		{23, "17"},
		{24, "1818"},
		{255, "18ff"},
		{256, "190100"},
		{65536, "1a00010000"},
	} {
		got := seEncode(t, securityevent.Record{
			Count:   1,
			Entries: []securityevent.Entry{{At: tc.at, Kind: seKindSignal, What: 1, Result: 0}},
		})
		want := append(seHex(t, tc.want), 0x02)
		require.Equal(t, []byte{0xa4, 0x01}, got[seHeadLen:seHeadLen+2], "at %d", tc.at)
		require.Equal(t, want, got[seHeadLen+2:seHeadLen+2+len(want)], "at %d", tc.at)
	}

	got := seEncode(t, securityevent.Record{
		Count:   1,
		Entries: []securityevent.Entry{{At: 0, Kind: seKindAction, What: 1, Result: 24}},
	})
	require.Equal(t, seHex(t, "041818"), got[20:23])
}

// test_a_full_record_carries_its_dropped_count
func TestSecurityEventFullRecordMatchesC(t *testing.T) {
	r := securityevent.Record{Count: 32, Dropped: 300}
	wantLen := 17
	for i := 0; i < 32; i++ {
		r.Entries = append(r.Entries, securityevent.Entry{At: uint32(100 + i), Kind: seKindSignal, What: uint8(i), Result: 0})
		wantLen += 10
		if i >= 24 {
			wantLen++
		}
	}
	got := seEncode(t, r)
	require.Equal(t, seHex(t, "a13a00011854a30118200219012c039820"), got[:17])
	require.Len(t, got, wantLen)
	require.LessOrEqual(t, len(got), 529) // TFW_HSM_CLAIMS_MAX
}

// test_dropped_saturates_in_the_encoding
func TestSecurityEventDroppedSaturatesMatchesC(t *testing.T) {
	r := securityevent.Record{Count: 32, Dropped: 0xFFFF}
	for i := 0; i < 32; i++ {
		r.Entries = append(r.Entries, securityevent.Entry{At: uint32(i), Kind: seKindSignal, What: uint8(i), Result: 0})
	}
	got := seEncode(t, r)
	require.Equal(t, seHex(t, "0219ffff039820"), got[10:17])
}

// test_the_detached_digest_is_sha256_of_the_claims_set
func TestSecurityEventDetachedDigestMatchesC(t *testing.T) {
	want := seHex(t, "822f5820fecdc391e0f949cbd6ac73a0cbe90a1c211c10f0489786310061821b6df59b2f")
	got, err := securityevent.DetachedDigest(seEncode(t, securityevent.Record{}), securityevent.AlgSHA256)
	require.NoError(t, err)
	require.Len(t, got, 36)
	require.Equal(t, want, got)
}

// test_a_changed_entry_changes_the_digest
func TestSecurityEventEntryChangesDigest(t *testing.T) {
	digest := func(result uint8) []byte {
		d, err := securityevent.DetachedDigest(seEncode(t, securityevent.Record{
			Count:   1,
			Entries: []securityevent.Entry{{At: 7, Kind: seKindAction, What: 2, Result: result}},
		}), securityevent.AlgSHA256)
		require.NoError(t, err)
		return d
	}
	a, b := digest(0), digest(1)
	require.Len(t, a, 36)
	require.Len(t, b, 36)
	require.Equal(t, a[:4], b[:4])
	require.NotEqual(t, a[4:], b[4:])
}
