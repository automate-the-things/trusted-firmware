// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"errors"
	"fmt"
)

// cbor decodes the small subset the claims set and the CoSWID use: unsigned integers, byte
// and text strings, arrays and maps. Definite lengths only, which is also a
// property the encoder is required to have (core-deterministic CBOR).
type cbor struct{ b []byte }

func (c *cbor) next() any {
	head := c.b[0]
	major, info := head>>5, uint64(head&0x1f)
	c.b = c.b[1:]
	switch {
	case info == 24:
		info, c.b = uint64(c.b[0]), c.b[1:]
	case info == 25:
		info, c.b = uint64(c.b[0])<<8|uint64(c.b[1]), c.b[2:]
	case info > 25:
		panic(fmt.Sprintf("cbor: unsupported head %#x", head))
	}
	switch major {
	case 0:
		return info
	case 2:
		v := append([]byte(nil), c.b[:info]...)
		c.b = c.b[info:]
		return v
	case 3:
		v := string(c.b[:info])
		c.b = c.b[info:]
		return v
	case 4:
		out := make([]any, info)
		for i := range out {
			out[i] = c.next()
		}
		return out
	case 1:
		// -16, COSE's SHA-256, in submods' Detached Submodule Digest.
		return -1 - int64(info)
	case 5:
		// The claims set's maps are keyed by integers; submods (266), in a
		// version-2 claims set, is keyed by text.
		if info > 0 && c.b[0]>>5 == 3 {
			out := make(map[string]any, info)
			for i := uint64(0); i < info; i++ {
				k := c.next().(string)
				out[k] = c.next()
			}
			return out
		}
		out := make(map[uint64]any, info)
		for i := uint64(0); i < info; i++ {
			k := c.next().(uint64)
			out[k] = c.next()
		}
		return out
	}
	panic(fmt.Sprintf("cbor: unsupported major type %d", major))
}

// readCBOR decodes exactly one item of that subset from b.
func readCBOR(b []byte) (v any, err error) {
	defer func() {
		if r := recover(); r != nil {
			v, err = nil, fmt.Errorf("not the CBOR subset the firmware emits: %v", r)
		}
	}()
	c := &cbor{b: b}
	v = c.next()
	if len(c.b) != 0 {
		return nil, errors.New("trailing bytes after the CBOR item")
	}
	return v, nil
}
