package tfw

import (
	"bytes"
	"testing"

	"github.com/jeremyhahn/trusted-firmware/sdk/go/internal/vectors"
)

// The parsers below read bytes a device or a file supplies, so the rule of
// FuzzReplyParsers holds for them too: a panic in any of them is a host a
// malicious or malfunctioning device (or a crafted image file) can crash.

// cborWalk checks what cborDecode promises of a value it returns: nesting
// no deeper than cborMaxDepth allows, strings that together fit in the input
// they came from, and byte strings capped at their length so a caller's
// append cannot write over the input. It returns the string bytes it saw.
func cborWalk(t *testing.T, v any, depth int) int {
	t.Helper()
	if depth > cborMaxDepth {
		t.Fatalf("value nested %d deep, past the limit of %d", depth, cborMaxDepth)
	}
	switch x := v.(type) {
	case uint64:
		return 0
	case string:
		return len(x)
	case []byte:
		if cap(x) != len(x) {
			t.Fatalf("byte string has cap %d past its length %d: an append writes over the input", cap(x), len(x))
		}
		return len(x)
	case []any:
		n := 0
		for _, e := range x {
			n += cborWalk(t, e, depth+1)
		}
		return n
	case map[uint64]any:
		n := 0
		for _, e := range x {
			n += cborWalk(t, e, depth+1)
		}
		return n
	default:
		t.Fatalf("decoded a %T, a type cborDecode does not return", v)
		return 0
	}
}

func FuzzCBORDecode(f *testing.F) {
	with := []byte(vectors.AppEvWithUccs)
	without := []byte(vectors.AppEvWithoutUccs)
	f.Add([]byte{})
	f.Add(with)
	f.Add(without)
	// The CoSWID maps inside the two vectors, which decode on their own.
	for _, v := range [][]byte{with, without} {
		if i := bytes.Index(v, []byte{0x58, 0x54, 0xa5}); i >= 0 && i+2+0x54 <= len(v) {
			f.Add(v[i+2 : i+2+0x54])
		}
	}
	// The truncations and appends the mutate tests refuse.
	f.Add(with[:len(with)-1])
	f.Add(with[:len(with)/2])
	f.Add(append(bytes.Clone(without), 0x00))
	// The nesting limits TestCBORLimits pins: at the limit and one past it.
	f.Add(nest(cborMaxDepth, false, 0x00))
	f.Add(nest(cborMaxDepth+1, false, 0x00))
	f.Add(nest(cborMaxDepth, true, 0x00))
	f.Add(nest(cborMaxDepth+1, true, 0x00))
	// Heads whose argument claims more than the input holds.
	f.Add([]byte{0x5b, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff})
	f.Add([]byte{0x9b, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff})
	f.Add([]byte{0xbb, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff})
	f.Add([]byte{0x62, 0xff, 0xfe}) // text that is not UTF-8
	f.Add([]byte{0xa2, 0x00, 0x00, 0x00, 0x00})

	f.Fuzz(func(t *testing.T, b []byte) {
		// No length bound: cborDecode sets none, and every count it reads
		// is checked against the bytes left, so any length is fair input.
		v, err := cborDecode(b)
		if err != nil {
			if v != nil {
				t.Fatalf("returned %v beside error %v", v, err)
			}
			return
		}
		if n := cborWalk(t, v, 0); n > len(b) {
			t.Fatalf("decoded %d string bytes from %d bytes of input", n, len(b))
		}
	})
}
