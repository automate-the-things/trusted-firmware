// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"bytes"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"os"
	"regexp"
	"slices"
	"strings"
	"testing"
)

// The activate Sig_structure for measurement 00..1f, version 7, mode 0: the
// literal sdk/go/cmd/tfwctl/ota_activate_sig_test.go pins, which
// boot/boot_cose.c's bytes match.
const activateVector = "846a5369676e61747572653143a1012640583684707466772d6f74612d61637469766174655820" +
	"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f0700"

func TestActivateMessageIsTheVector(t *testing.T) {
	s := &signer{version: 7}
	for i := range s.measurement {
		s.measurement[i] = byte(i)
	}
	want, _ := hex.DecodeString(activateVector)
	if got := s.activateMessage(0); !bytes.Equal(got, want) {
		t.Fatalf("structure %x, want %x", got, want)
	}
}

func TestConfirmMessageIsTheConfirmPayload(t *testing.T) {
	s := &signer{version: 300}
	got := s.confirmMessage()
	// ["Signature1", h'A10126', h'', bstr .cbor ["tfw-ota-confirm", bstr32, 300]]
	head := append([]byte{0x84, 0x6A}, "Signature1"...)
	head = append(head, 0x43, 0xA1, 0x01, 0x26, 0x40, 0x58, 1+1+15+2+32+3, 0x83, 0x6F)
	head = append(head, "tfw-ota-confirm"...)
	head = append(head, 0x58, 0x20)
	want := append(append(head, make([]byte, 32)...), 0x19, 0x01, 0x2C)
	if !bytes.Equal(got, want) {
		t.Fatalf("structure %x, want %x", got, want)
	}
}

// image builds an ESP-IDF image with one segment, its appended SHA-256 and a
// trailer v1 carrying version, as l0_seal.py lays it out.
func image(version uint32, measurement []byte) []byte {
	img := make([]byte, espHeaderLen)
	img[0], img[1], img[espHashAppended] = espMagic, 1, 1
	img = binary.LittleEndian.AppendUint32(img, 0x3C000000) // load address
	img = binary.LittleEndian.AppendUint32(img, 37)         // length
	img = append(img, make([]byte, 37)...)
	for len(img)%16 != 15 {
		img = append(img, 0)
	}
	img = append(img, 0xEF) // the checksum byte
	digest := sha256.Sum256(img)
	img = append(img, digest[:]...)
	tr := make([]byte, trailerLen)
	binary.LittleEndian.PutUint32(tr, trailerMagic)
	binary.LittleEndian.PutUint16(tr[trVersion:], trailerVersion)
	binary.LittleEndian.PutUint32(tr[trImageVersion:], version)
	if measurement == nil {
		measurement = digest[:]
	}
	copy(tr[trMeasurement:], measurement)
	return append(img, tr...)
}

func TestTrailerOfFindsTheTrailerAfterTheDigest(t *testing.T) {
	img := image(2, nil)
	version, m, err := trailerOf(img)
	if err != nil {
		t.Fatal(err)
	}
	digest := img[len(img)-trailerLen-32 : len(img)-trailerLen]
	if version != 2 || !bytes.Equal(m[:], digest) {
		t.Fatalf("version %d measurement %x", version, m)
	}
}

func TestTrailerOfRefuses(t *testing.T) {
	short := image(1, nil)
	noHash := image(1, nil)
	noHash[espHashAppended] = 0
	notESP := image(1, nil)
	notESP[0] = 0
	noMagic := image(1, nil)
	noMagic[len(noMagic)-trailerLen] ^= 1
	for name, img := range map[string][]byte{
		"not an ESP-IDF image": notESP,
		"no appended SHA-256":  noHash,
		"ends before trailer":  short[:len(short)-1],
		"no trailer magic":     noMagic,
		"measurement differs":  image(1, make([]byte, 32)),
	} {
		if _, _, err := trailerOf(img); err == nil {
			t.Errorf("%s: no error", name)
		}
	}
}

// vector returns the bytes testdata/uccs_vectors.h defines as name, a macro
// of \xNN strings.
func vector(t *testing.T, name string) []byte {
	t.Helper()
	src, err := os.ReadFile("../../../../testdata/uccs_vectors.h")
	if err != nil {
		t.Fatal(err)
	}
	body := regexp.MustCompile(`#define ` + name + ` \\\n((?:\s*"[^"]*" ?\\?\n)+)`).FindSubmatch(src)
	if body == nil {
		t.Fatalf("testdata/uccs_vectors.h defines no %s", name)
	}
	digits := strings.NewReplacer(`\x`, "", `"`, "", `\`, "", " ", "", "\n", "").Replace(string(body[1]))
	out, err := hex.DecodeString(digits)
	if err != nil {
		t.Fatal(err)
	}
	return out
}

// coswid is the reference CoSWID of an image: its layers as name and digest,
// written from RFC 9393's keys as scripts/ref_coswid.py lays it out.
func coswid(tag []byte, version string, layers ...[]byte) []byte {
	out := append([]byte{0xA6, 0x00, 0x50}, tag...)
	out = append(out, "\x01\x63tfw\x02\xA2\x18\x1F\x63tfw\x18\x21\x01\x06\xA1\x11"...)
	if n := len(layers) / 2; n > 1 {
		out = append(out, 0x80|byte(n))
	}
	for i := 0; i < len(layers); i += 2 {
		out = append(out, 0xA2, 0x07, 0x82, 0x01, 0x58, 0x20)
		out = append(out, layers[i+1]...)
		out = append(out, 0x18, 0x18, 0x60|byte(len(layers[i])))
		out = append(out, layers[i]...)
	}
	out = append(out, 0x0C, 0x00, 0x0D, 0x60|byte(len(version)))
	return append(out, version...)
}

func TestLayersMatchTheReference(t *testing.T) {
	tag, fwHash, appHash := vector(t, "TFWV_UCCS_V3_TAG_ID"), vector(t, "TFWV_UCCS_FWHASH"), vector(t, "TFWV_UCCS_APPHASH")
	fw, app := []byte("fw"), []byte("app")
	other := sha256.Sum256(tag)
	one, two := []string{"fw"}, []string{"fw", "app"}
	oneSet, twoSet := vector(t, "TFWV_UCCS_V3_FW"), vector(t, "TFWV_UCCS_V3_FW_APP")
	ref := coswid(tag, "0.5.1", fw, fwHash, app, appHash)
	for name, c := range map[string]struct {
		uccs, ref []byte
		want      []string
		refusal   string // empty: a match
	}{
		"fw alone":              {oneSet, coswid(tag, "0.5.1", fw, fwHash), one, ""},
		"fw and app":            {twoSet, ref, two, ""},
		"with the event record": {vector(t, "TFWV_UCCS_V3_FW_APP_HSM"), ref, two, ""},
		"another fw":            {twoSet, coswid(tag, "0.5.1", fw, other[:], app, appHash), two, `layer "fw" is ba7816bf`},
		"another app":           {twoSet, coswid(tag, "0.5.1", fw, fwHash, app, other[:]), two, `layer "app" is e3b0c442`},
		"the digests swapped":   {twoSet, coswid(tag, "0.5.1", fw, appHash, app, fwHash), two, `layer "fw"`},
		"another build's tag":   {twoSet, coswid(other[:16], "0.5.1", fw, fwHash, app, appHash), two, "another build's"},
		"another version":       {twoSet, coswid(tag, "0.5.2", fw, fwHash, app, appHash), two, "differs elsewhere"},
		"no app in the set":     {oneSet, ref, two, "names the layers fw, want fw,app"},
		"an app not asked for":  {twoSet, ref, one, "names the layers fw,app, want fw"},
		"version 1's set":       {vector(t, "TFWV_UCCS"), ref, two, "names no layers"},
		"an empty reference":    {twoSet, nil, two, "not a CoSWID"},
		"a tag with no payload": {twoSet, ref[:coswidTagEnd], two, "no payload"},
	} {
		layers, err := layersMatch(c.uccs, c.ref, c.want)
		switch {
		case c.refusal == "" && (err != nil || len(layers) != len(c.want)):
			t.Errorf("%s: layers %v, error %v", name, layers, err)
		case c.refusal != "" && (err == nil || !strings.Contains(err.Error(), c.refusal)):
			t.Errorf("%s: error %v, want one that says %q", name, err, c.refusal)
		}
	}
	if layers, err := layersMatch(twoSet, slices.Clip(ref), two); err != nil || !bytes.Equal(layers[0].Measurement[:], fwHash) {
		t.Errorf("fw is %v (%v), want %x", layers, err, fwHash)
	}
}
