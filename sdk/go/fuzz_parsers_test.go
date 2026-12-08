package tfw

import (
	"bytes"
	"encoding/binary"
	"errors"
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

func FuzzParseImage(f *testing.F) {
	f.Add([]byte{})
	f.Add(make([]byte, ImagePage))
	f.Add(sealedStream(4, 600, nil))
	f.Add(sealedStream(4, 600, envelope))
	f.Add(sealedStream(1, ImagePage-ImageTrailerLen, nil))   // no room for an envelope length
	f.Add(sealedStream(1, ImagePage-ImageTrailerLen-1, nil)) // one byte of room
	f.Add(sealedStream(1, ImagePage-ImageTrailerLen-2, nil)) // room for the length, 0xffff: none
	for _, span := range []string{
		vectors.TrailerATmega328PSpan, vectors.TrailerESP32P4PoESpan,
		vectors.TrailerReservedFlagSpan, vectors.TrailerDevImageSpan,
	} {
		f.Add(streamAroundSpan(span))
	}
	// An envelope claiming more room than the stream holds.
	long := sealedStream(2, 100, envelope)
	long[100], long[101] = 0xff, 0x7f
	f.Add(long)

	f.Fuzz(func(t *testing.T, b []byte) {
		// No length bound: ParseImage sets none, and an image file may be
		// any size; every offset it reads is checked against the stream.
		img, err := ParseImage(b)
		if err != nil {
			if img != nil {
				t.Fatalf("returned an image beside error %v", err)
			}
			for _, want := range []error{ErrImagePages, ErrImageMagic, ErrImageVersion,
				ErrImageLength, ErrImageBoard, ErrImageEnvelope} {
				if errors.Is(err, want) {
					return
				}
			}
			t.Fatalf("error %v wraps none of the ErrImage values", err)
		}
		if !bytes.Equal(img.Stream, b) {
			t.Fatal("Stream is not the bytes given")
		}
		room := len(b) - ImageTrailerLen
		if img.Len == 0 || int64(img.Len) > int64(room) {
			t.Fatalf("Len %d outside 1..%d, the stream before its trailer", img.Len, room)
		}
		tr := b[room:]
		if img.Board == 0 || byte(img.Board) != tr[6] || img.Flags != tr[7] {
			t.Fatalf("Board %#x, Flags %#x: not the trailer's %#x, %#x", img.Board, img.Flags, tr[6], tr[7])
		}
		if !bytes.Equal(img.Measurement[:], tr[16:48]) {
			t.Fatal("Measurement is not the trailer's")
		}
		if img.Envelope == nil {
			return
		}
		start := int(img.Len) + 2
		end := start + len(img.Envelope)
		if len(img.Envelope) == 0 || len(img.Envelope) > ImageEnvelopeMax || end > room {
			t.Fatalf("envelope of %d bytes at %d: past the room of %d or the limit of %d",
				len(img.Envelope), start, room, ImageEnvelopeMax)
		}
		if !bytes.Equal(img.Envelope, b[start:end]) {
			t.Fatal("Envelope is not the bytes after its length")
		}
	})
}

func FuzzNetConfigUnmarshal(f *testing.F) {
	f.Add([]byte{})
	f.Add(netcfgVector)
	f.Add(netcfgVector[:NetConfigLen-1])
	f.Add(append(bytes.Clone(netcfgVector), 0x00))
	badCRC := bytes.Clone(netcfgVector)
	badCRC[NetConfigLen-1] ^= 0x01
	f.Add(badCRC)
	var c NetConfig
	if err := c.UnmarshalBinary(netcfgVector); err == nil {
		c.DHCP = true
		if b, err := c.MarshalBinary(); err == nil {
			f.Add(b)
		}
	}

	f.Fuzz(func(t *testing.T, b []byte) {
		netcfgRoundTrip(t, b)
		// The CRC turns away nearly every mutation before a field is read;
		// fuzz the fields too, under a CRC that matches them.
		if len(b) == NetConfigLen {
			fixed := bytes.Clone(b)
			binary.LittleEndian.PutUint16(fixed[netcfgOffCRC:], CRC16(fixed[:netcfgOffCRC]))
			netcfgRoundTrip(t, fixed)
		}
	})
}

// netcfgRoundTrip checks UnmarshalBinary on b: a *NetConfigError or the
// fields b carries, and MarshalBinary(UnmarshalBinary(b)) gives b back
// wherever the host can write the block.
func netcfgRoundTrip(t *testing.T, b []byte) {
	t.Helper()
	var c NetConfig
	if err := c.UnmarshalBinary(b); err != nil {
		var e *NetConfigError
		if !errors.As(err, &e) {
			t.Fatalf("error %v is not a *NetConfigError", err)
		}
		return
	}
	if !netcfgEqual(c, netcfgByHand(b)) {
		t.Fatalf("decoded to %+v, not the bytes it carries", c)
	}
	// MarshalBinary refuses what the device may hold but the host never
	// writes (a multicast MAC, a broken mask); where it accepts, the
	// block must come back the same, and byte for byte when the flags
	// carry only the bit the host knows.
	out, err := c.MarshalBinary()
	if err != nil {
		return
	}
	var back NetConfig
	if err := back.UnmarshalBinary(out); err != nil {
		t.Fatalf("re-encoded block does not decode: %v", err)
	}
	if !netcfgEqual(back, c) {
		t.Fatalf("round trip %+v -> %+v", c, back)
	}
	if b[netcfgOffFlags]&^netcfgFlagDHCP == 0 && !bytes.Equal(out, b) {
		t.Fatalf("re-encoded %x, read %x", out, b)
	}
}
