// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

//go:build qemu || simavr

package main

import (
	"bytes"
	"errors"
	"fmt"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
)

// referenceFirmware is the "fw" file-entry's digest in the reference CoSWID,
// found by the entry's bytes as scripts/ref_coswid.py writes them:
// {7: [1, h'<32 bytes>'], 24: "fw"}.
func referenceFirmware(ref []byte) ([]byte, error) {
	head := []byte{0xA2, 0x07, 0x82, 0x01, 0x58, 0x20}
	tail := []byte{0x18, 0x18, 0x62, 'f', 'w'}
	var found []byte
	for i := 0; i+len(head)+tfw.ApplicationEvidenceLen+len(tail) <= len(ref); i++ {
		digest := i + len(head)
		end := digest + tfw.ApplicationEvidenceLen
		if !bytes.HasPrefix(ref[i:], head) || !bytes.HasPrefix(ref[end:], tail) {
			continue
		}
		if found != nil {
			return nil, errors.New("the reference CoSWID holds two fw file-entries")
		}
		found = ref[digest:end]
	}
	if found == nil {
		return nil, fmt.Errorf("the reference CoSWID holds no fw file-entry: %x", ref)
	}
	return found, nil
}
