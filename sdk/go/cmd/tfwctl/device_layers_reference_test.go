// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"bytes"
	"errors"
	"fmt"
	"testing"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

// The RFC 9393 keys referenceFirmware reads, and the evidence key it refuses.
const (
	refEvidence = 3
	refPayload  = 6
	refHash     = 7
	refFile     = 17
	refFSName   = 24
)

// referenceFirmware is the "fw" file-entry's digest in the reference CoSWID
// scripts/ref_coswid.py writes, read from its payload (6) and nowhere else. A
// tag that carries evidence (3) is what a device measured, not a reference.
func referenceFirmware(ref []byte) ([]byte, error) {
	v, err := readCBOR(ref)
	if err != nil {
		return nil, fmt.Errorf("the reference CoSWID: %w", err)
	}
	tag, ok := v.(map[uint64]any)
	if !ok {
		return nil, errors.New("the reference CoSWID is not a map")
	}
	if _, ok := tag[refEvidence]; ok {
		return nil, errors.New("the reference CoSWID carries evidence (3), want a payload (6)")
	}
	payload, ok := tag[refPayload].(map[uint64]any)
	if !ok {
		return nil, errors.New("the reference CoSWID holds no payload (6)")
	}
	// file (17) is the bare entry of one layer, or an array of two or more.
	files, ok := payload[refFile].([]any)
	if !ok {
		files = []any{payload[refFile]}
	}
	var found []byte
	for _, f := range files {
		entry, _ := f.(map[uint64]any)
		if entry[refFSName] != "fw" {
			continue
		}
		if found != nil {
			return nil, errors.New("the reference CoSWID holds two fw file-entries")
		}
		hash, _ := entry[refHash].([]any)
		if len(hash) != 2 || hash[0] != uint64(1) { // 1 = sha-256
			return nil, fmt.Errorf("the fw file-entry's hash is %v, want [1, sha-256]", hash)
		}
		digest, _ := hash[1].([]byte)
		if len(digest) != tfw.ApplicationEvidenceLen {
			return nil, fmt.Errorf("the fw file-entry's digest is %x, want %d bytes", digest, tfw.ApplicationEvidenceLen)
		}
		found = digest
	}
	if found == nil {
		return nil, fmt.Errorf("the reference CoSWID holds no fw file-entry: %x", ref)
	}
	return found, nil
}

// refEntry is a file-entry as scripts/ref_coswid.py writes one:
// {7: [1, h'<digest>'], 24: "<name>"}.
func refEntry(name string, digest []byte) []byte {
	out := append([]byte{0xA2, refHash, 0x82, 0x01, 0x58, byte(len(digest))}, digest...)
	return append(append(out, 0x18, refFSName, 0x60|byte(len(name))), name...)
}

// refTag is a CBOR map of up to 23 items, each its key and its value's bytes.
func refTag(items ...[]byte) []byte {
	return append([]byte{0xA0 | byte(len(items))}, bytes.Join(items, nil)...)
}

// refFiles is the item {key: {17: files}}, files an array unless it is one.
func refFiles(key byte, entries ...[]byte) []byte {
	out := []byte{key, 0xA1, refFile}
	if len(entries) != 1 {
		out = append(out, 0x80|byte(len(entries)))
	}
	return append(out, bytes.Join(entries, nil)...)
}

func TestReferenceFirmwareReadsThePayload(t *testing.T) {
	want, other := fill(tfw.ApplicationEvidenceLen, 0x11), fill(tfw.ApplicationEvidenceLen, 0x22)
	fw, app := refEntry("fw", want), refEntry("app", other)
	elsewhere := append([]byte{0x05}, refEntry("fw", other)...)

	for name, ref := range map[string][]byte{
		"one layer":                         refTag(refFiles(refPayload, fw)),
		"two layers":                        refTag(refFiles(refPayload, fw, app)),
		"fw last":                           refTag(refFiles(refPayload, app, fw)),
		"another fw entry before a payload": refTag(elsewhere, refFiles(refPayload, fw)),
	} {
		t.Run(name, func(t *testing.T) {
			got, err := referenceFirmware(ref)
			require.NoError(t, err)
			assert.Equal(t, want, got)
		})
	}
}

func TestReferenceFirmwareRefusals(t *testing.T) {
	digest := fill(tfw.ApplicationEvidenceLen, 0x11)
	fw, app := refEntry("fw", digest), refEntry("app", digest)
	sha384 := bytes.Clone(fw)
	sha384[3] = 0x07 // the IANA registry's sha-384
	whole := refTag(refFiles(refPayload, fw))

	for name, c := range map[string]struct {
		ref  []byte
		want string
	}{
		"evidence in place of a payload": {refTag(refFiles(refEvidence, fw)), "carries evidence (3)"},
		"evidence beside a payload":      {refTag(refFiles(refEvidence, fw), refFiles(refPayload, fw)), "carries evidence (3)"},
		"fw outside the payload only":    {refTag(append([]byte{0x05}, fw...), refFiles(refPayload, app)), "no fw file-entry"},
		"no payload":                     {refTag(append([]byte{0x05}, fw...)), "no payload (6)"},
		"no fw":                          {refTag(refFiles(refPayload, app)), "no fw file-entry"},
		"two fw":                         {refTag(refFiles(refPayload, fw, fw)), "two fw file-entries"},
		"another hash algorithm":         {refTag(refFiles(refPayload, sha384)), "want [1, sha-256]"},
		"a short digest":                 {refTag(refFiles(refPayload, refEntry("fw", digest[1:]))), "want 32 bytes"},
		"not a map":                      {[]byte{0x80}, "not a map"},
		"cut short":                      {whole[:len(whole)-1], "not the CBOR subset"},
		"trailing bytes":                 {append(bytes.Clone(whole), 0x00), "trailing bytes"},
		"empty":                          {nil, "not the CBOR subset"},
	} {
		t.Run(name, func(t *testing.T) {
			got, err := referenceFirmware(c.ref)
			require.ErrorContains(t, err, c.want)
			assert.Nil(t, got)
		})
	}
}
