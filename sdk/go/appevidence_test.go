// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package tfw

import (
	"bytes"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/asn1"
	"encoding/binary"
	"math/big"
	"os"
	"strconv"
	"strings"
	"testing"
	"time"

	"github.com/stretchr/testify/require"

	"github.com/jeremyhahn/trusted-firmware/sdk/go/internal/vectors"
)

// kv and cmap give the test encoder maps in the order the device writes them,
// which is what makes a rebuilt claims set comparable to the literal vector.
type kv struct {
	k uint64
	v any
}
type cmap []kv

// rawCBOR is an item enc writes as is: the text-keyed submods map.
type rawCBOR []byte

func encHead(major byte, n uint64) []byte {
	switch {
	case n < 24:
		return []byte{major<<5 | byte(n)}
	case n < 1<<8:
		return []byte{major<<5 | 24, byte(n)}
	case n < 1<<16:
		return binary.BigEndian.AppendUint16([]byte{major<<5 | 25}, uint16(n))
	default:
		return binary.BigEndian.AppendUint32([]byte{major<<5 | 26}, uint32(n))
	}
}

func enc(v any) []byte {
	switch x := v.(type) {
	case uint64:
		return encHead(0, x)
	case []byte:
		return append(encHead(2, uint64(len(x))), x...)
	case string:
		return append(encHead(3, uint64(len(x))), x...)
	case []any:
		out := encHead(4, uint64(len(x)))
		for _, e := range x {
			out = append(out, enc(e)...)
		}
		return out
	case cmap:
		out := encHead(5, uint64(len(x)))
		for _, e := range x {
			out = append(out, enc(e.k)...)
			out = append(out, enc(e.v)...)
		}
		return out
	case rawCBOR:
		return x
	}
	panic("enc: unsupported type")
}

// parts are the claims set's pieces, each replaceable by a test.
type parts struct {
	file, evidence, coswid cmap
	coswidBytes            any // the content of the [258, content] pair
	ct                     any // the content type
	pair, meas             any
	claims                 cmap
}

// build assembles the claims set from the inside out; mut, when not nil, is
// called after each layer's default is set so it can replace that layer.
func build(t *testing.T, ev []byte, mut func(layer string, p *parts)) []byte {
	t.Helper()
	w := []byte(vectors.AppEvWithUccs)
	nonce, ueid, tagID := w[4:36], w[40:57], w[70:86]
	if mut == nil {
		mut = func(string, *parts) {}
	}
	p := &parts{}
	p.file = cmap{{7, []any{uint64(1), ev}}, {24, "app"}}
	mut("file", p)
	p.evidence = cmap{{17, p.file}}
	mut("evidence", p)
	p.coswid = cmap{
		{0, tagID}, {1, "tfw"}, {2, cmap{{31, "tfw"}, {33, uint64(1)}}},
		{3, p.evidence}, {12, uint64(0)},
	}
	mut("coswid", p)
	p.coswidBytes = enc(p.coswid)
	p.ct = uint64(258)
	mut("content", p)
	p.pair = []any{p.ct, p.coswidBytes}
	mut("pair", p)
	p.meas = []any{p.pair}
	mut("meas", p)
	p.claims = cmap{{10, nonce}, {256, ueid}, {273, p.meas}}
	mut("claims", p)
	return enc(p.claims)
}

// The encoder above rebuilds both literal vectors byte for byte, so the
// refusals below are each one change away from what the device writes.
func TestApplicationEvidenceBuilderMatchesTheVectors(t *testing.T) {
	require.Equal(t, []byte(vectors.AppEvWithUccs), build(t, []byte(vectors.AppEvExample), nil))
	w := []byte(vectors.AppEvWithoutUccs)
	require.Equal(t, w, build(t, w[111:143], nil))
}

func TestApplicationEvidenceWithTheClaim(t *testing.T) {
	ev, err := ApplicationEvidence([]byte(vectors.AppEvWithUccs))
	require.NoError(t, err)
	require.Equal(t, []byte(vectors.AppEvExample), ev[:])
}

// With no application supplying evidence, 273 holds the firmware measurement:
// the claim is present and is not zeros.
func TestApplicationEvidenceWithoutTheClaim(t *testing.T) {
	ev, err := ApplicationEvidence([]byte(vectors.AppEvWithoutUccs))
	require.NoError(t, err)
	require.Equal(t, []byte(vectors.AppEvWithoutUccs)[111:143], ev[:])
	require.NotEqual(t, [ApplicationEvidenceLen]byte{}, ev)
}

// One case per refusal. Each is the with-claim vector with one change.
func TestApplicationEvidenceRefusals(t *testing.T) {
	ex := []byte(vectors.AppEvExample)
	at := func(layer string, f func(p *parts)) func(string, *parts) {
		return func(l string, p *parts) {
			if l == layer {
				f(p)
			}
		}
	}
	w := []byte(vectors.AppEvWithUccs)
	cases := []struct {
		name string
		uccs []byte
	}{
		{"truncated", w[:len(w)-1]},
		{"trailing byte", append(append([]byte{}, w...), 0x00)},
		{"not a map", enc([]any{uint64(1)})},
		{"no 273", build(t, ex, at("claims", func(p *parts) { p.claims = p.claims[:2] }))},
		{"273 not an array", build(t, ex, at("meas", func(p *parts) { p.meas = uint64(1) }))},
		{"273 two entries", build(t, ex, at("meas", func(p *parts) { p.meas = []any{p.pair, p.pair} }))},
		{"273 no entries", build(t, ex, at("meas", func(p *parts) { p.meas = []any{} }))},
		{"entry not a pair", build(t, ex, at("pair", func(p *parts) { p.pair = []any{p.ct, p.coswidBytes, p.ct} }))},
		{"content type 257", build(t, ex, at("content", func(p *parts) { p.ct = uint64(257) }))},
		{"content type 259", build(t, ex, at("content", func(p *parts) { p.ct = uint64(259) }))},
		{"content type text", build(t, ex, at("content", func(p *parts) { p.ct = "258" }))},
		{"content not bytes", build(t, ex, at("content", func(p *parts) { p.coswidBytes = "tag" }))},
		{"CoSWID not CBOR", build(t, ex, at("content", func(p *parts) { p.coswidBytes = []byte{0xff} }))},
		{"CoSWID not a map", build(t, ex, at("content", func(p *parts) { p.coswidBytes = enc(uint64(3)) }))},
		{"no evidence (3)", build(t, ex, at("coswid", func(p *parts) { p.coswid = append(p.coswid[:3], p.coswid[4]) }))},
		{"evidence two keys", build(t, ex, at("evidence", func(p *parts) { p.evidence = append(p.evidence, kv{18, uint64(0)}) }))},
		{"evidence no file", build(t, ex, at("evidence", func(p *parts) { p.evidence = cmap{{18, p.file}} }))},
		{"fs-name not app", build(t, ex, at("file", func(p *parts) { p.file[1].v = "bpp" }))},
		{"no fs-name", build(t, ex, at("file", func(p *parts) { p.file = p.file[:1] }))},
		{"file third key", build(t, ex, at("file", func(p *parts) { p.file = append(p.file, kv{25, uint64(0)}) }))},
		{"hash not an entry", build(t, ex, at("file", func(p *parts) { p.file[0].v = []any{uint64(1)} }))},
		{"hash-alg 7", build(t, ex, at("file", func(p *parts) { p.file[0].v = []any{uint64(7), ex} }))},
		{"hash-alg text", build(t, ex, at("file", func(p *parts) { p.file[0].v = []any{"sha-256", ex} }))},
		{"hash-value text", build(t, ex, at("file", func(p *parts) { p.file[0].v = []any{uint64(1), "app"} }))},
		{"width 31", build(t, ex[:31], nil)},
		{"width 33", build(t, append(append([]byte{}, ex...), 0x00), nil)},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			_, err := ApplicationEvidence(c.uccs)
			var ee *EvidenceError
			require.ErrorAs(t, err, &ee)
			require.ErrorIs(t, err, ErrBadFormat)
			require.Contains(t, err.Error(), "tfw: malformed evidence: ")
		})
	}
}

// aliasCert returns a certificate carrying extValue as its
// tcg-dice-UCCS-evidence extension, or no such extension when extValue is nil.
func aliasCert(t *testing.T, extValue []byte, before ...pkix.Extension) []byte {
	t.Helper()
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	require.NoError(t, err)
	tmpl := &x509.Certificate{
		SerialNumber: big.NewInt(0x40),
		Subject:      pkix.Name{CommonName: "tfw Alias"},
		NotBefore:    time.Date(2020, 1, 1, 0, 0, 0, 0, time.UTC),
		NotAfter:     time.Date(9999, 12, 31, 23, 59, 59, 0, time.UTC),
	}
	tmpl.ExtraExtensions = append(tmpl.ExtraExtensions, before...)
	if extValue != nil {
		tmpl.ExtraExtensions = append(tmpl.ExtraExtensions, pkix.Extension{Id: oidUCCSEvidence, Critical: true, Value: extValue})
	}
	der, err := x509.CreateCertificate(rand.Reader, tmpl, tmpl, &key.PublicKey, key)
	require.NoError(t, err)
	return der
}

func TestAliasUCCSReturnsTheClaimsSet(t *testing.T) {
	val, err := asn1.Marshal(struct{ UCCS []byte }{[]byte(vectors.AppEvWithUccs)})
	require.NoError(t, err)
	uccs, err := AliasUCCS(aliasCert(t, val))
	require.NoError(t, err)
	require.Equal(t, []byte(vectors.AppEvWithUccs), uccs)

	// An extension ahead of it is passed over, not mistaken for the evidence.
	// 1.3.6.1.4.1.32473 is the documentation enterprise number (RFC 5612).
	other := pkix.Extension{Id: asn1.ObjectIdentifier{1, 3, 6, 1, 4, 1, 32473, 1}, Value: []byte{0x05, 0x00}}
	uccs, err = AliasUCCS(aliasCert(t, val, other))
	require.NoError(t, err)
	require.Equal(t, []byte(vectors.AppEvWithUccs), uccs)
}

func TestAliasUCCSRefusals(t *testing.T) {
	val, err := asn1.Marshal(struct{ UCCS []byte }{[]byte(vectors.AppEvWithUccs)})
	require.NoError(t, err)
	cases := []struct {
		name string
		der  []byte
	}{
		{"not a certificate", []byte{0x30, 0x00}},
		{"no extension", aliasCert(t, nil)},
		{"not a UccsEvidence", aliasCert(t, []byte{0x04, 0x01, 0x00})},
		{"another OID only", aliasCert(t, nil, pkix.Extension{Id: asn1.ObjectIdentifier{2, 23, 133, 5, 4, 7}, Value: val})},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			_, err := AliasUCCS(c.der)
			var ee *EvidenceError
			require.ErrorAs(t, err, &ee)
			require.ErrorIs(t, err, ErrBadFormat)
		})
	}
}

// oidUCCSEvidenceLiteral is tcg-dice-UCCS-evidence spelt out, so a test does
// not inherit a change to the package's own variable.
var oidUCCSEvidenceLiteral = asn1.ObjectIdentifier{2, 23, 133, 5, 4, 6}

func uccsEvidence(t *testing.T, uccs []byte) []byte {
	t.Helper()
	val, err := asn1.Marshal(struct{ UCCS []byte }{uccs})
	require.NoError(t, err)
	return val
}

// AliasUCCS reads the extension named 2.23.133.5.4.6 and passes over any
// other, even one shaped like a UccsEvidence that comes first.
func TestAliasUCCSSkipsOtherExtensions(t *testing.T) {
	want := []byte(vectors.AppEvWithUccs)
	der := aliasCert(t, nil,
		pkix.Extension{Id: asn1.ObjectIdentifier{2, 23, 133, 5, 4, 5}, Value: uccsEvidence(t, []byte("decoy"))},
		pkix.Extension{Id: oidUCCSEvidenceLiteral, Critical: true, Value: uccsEvidence(t, want)},
	)
	got, err := AliasUCCS(der)
	require.NoError(t, err)
	require.Equal(t, want, got)
}

// A single trailing byte after the UccsEvidence is refused, not only two.
func TestAliasUCCSRefusesOneTrailingByte(t *testing.T) {
	val := append(uccsEvidence(t, []byte(vectors.AppEvWithUccs)), 0x00)
	_, err := AliasUCCS(aliasCert(t, nil, pkix.Extension{Id: oidUCCSEvidenceLiteral, Value: val}))
	var ee *EvidenceError
	require.ErrorAs(t, err, &ee)
	require.Equal(t, "trailing bytes after the UccsEvidence", ee.Reason)
}

// The file hash is exactly [hash-alg-id, hash-value]: a third entry is refused.
func TestApplicationEvidenceRefusesAThreeEntryHash(t *testing.T) {
	ex := []byte(vectors.AppEvExample)
	uccs := build(t, ex, func(layer string, p *parts) {
		if layer == "file" {
			p.file = cmap{{7, []any{uint64(1), ex, uint64(0)}}, {24, "app"}}
		}
	})
	_, err := ApplicationEvidence(uccs)
	var ee *EvidenceError
	require.ErrorAs(t, err, &ee)
	require.Equal(t, "file hash is not a [hash-alg-id, hash-value] entry", ee.Reason)
}

// An EvidenceError is ErrBadFormat and nothing else.
func TestEvidenceErrorMatchesOnlyErrBadFormat(t *testing.T) {
	_, err := ApplicationEvidence([]byte{0x01})
	require.ErrorIs(t, err, ErrBadFormat)
	for _, other := range []error{ErrShortFrame, ErrBadCRC, ErrPayloadTooLarge, ErrTimeout, StatusErrUnsupported} {
		require.NotErrorIs(t, err, other)
	}
}

// Every definite-length argument width decodes to the same value.
func TestCBORArgumentWidths(t *testing.T) {
	// Each width decodes its smallest value and refuses a value a narrower
	// head holds (RFC 8949 §4.2.1 preferred serialization).
	ok := map[uint64][]byte{
		24:      {0x18, 0x18},
		256:     {0x19, 0x01, 0x00},
		65536:   {0x1a, 0x00, 0x01, 0x00, 0x00},
		1 << 32: {0x1b, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00},
		42:      {0x18, 0x2a},
	}
	for want, b := range ok {
		v, err := cborDecode(b)
		require.NoError(t, err, "% x", b)
		require.Equal(t, want, v)
	}
	for _, b := range [][]byte{
		{0x18, 0x17},
		{0x19, 0x00, 0xff},
		{0x1a, 0x00, 0x00, 0xff, 0xff},
		{0x1b, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff},
		{0x19, 0x00, 0x2a},
		{0x1a, 0x00, 0x00, 0x00, 0x2a},
		{0x1b, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2a},
	} {
		_, err := cborDecode(b)
		require.Error(t, err, "% x", b)
	}
}

// A version-2 claims set (eat_profile 265, submods 266) answers the same
// CoSWID file hash a version-1 one does.
func TestApplicationEvidenceReadsAVersion2ClaimsSet(t *testing.T) {
	require.Equal(t, uccsV2, uccsV2With(t, nil, nil))
	ev, err := ApplicationEvidence(uccsV2)
	require.NoError(t, err)
	require.Equal(t, uccsV2FWHash, ev[:])
}

// SecurityEventDigest answers the "a6" entry exactly as the firmware wrote
// it: the Detached Submodule Digest 82 2F 58 20 and 32 bytes.
func TestSecurityEventDigestReturnsTheA6Entry(t *testing.T) {
	dsd, ok, err := SecurityEventDigest(uccsV2)
	require.NoError(t, err)
	require.True(t, ok)
	require.Equal(t, uccsV2A6, dsd)
}

// A version-1 claims set has no submods: no digest and no error.
func TestSecurityEventDigestIsAbsentOnVersion1(t *testing.T) {
	for _, v1 := range []string{vectors.AppEvWithUccs, vectors.AppEvWithoutUccs} {
		dsd, ok, err := SecurityEventDigest([]byte(v1))
		require.NoError(t, err)
		require.False(t, ok)
		require.Nil(t, dsd)
	}
}

// A set without oemid (258) and hwmodel (259) is read as version 1 or 2: a
// measurement tag that does not decode to the one "app" file is refused by
// SecurityEventDigest as ApplicationEvidence refuses it, a6 or not, never
// answered as a set with no layers.
func TestSecurityEventDigestRefusesAnUndecodableLegacyTag(t *testing.T) {
	ev := []byte(vectors.AppEvWithUccs)[111:143]
	// The HSM case is version 2: a6 only beside its eat_profile.
	a6 := then(insert(265, uccsProfileV2), insert(266, rawCBOR(append([]byte{0xA1, 0x62, 'a', '6'}, uccsV2A6...))))
	content := func(b func(valid []byte) []byte) func(string, *parts) {
		return func(layer string, p *parts) {
			if layer == "content" {
				p.coswidBytes = b(p.coswidBytes.([]byte))
			}
		}
	}
	for _, hsm := range []bool{false, true} {
		withA6 := func(mut func(string, *parts)) func(string, *parts) {
			return func(layer string, p *parts) {
				if mut != nil {
					mut(layer, p)
				}
				if hsm && layer == "claims" {
					p.claims = a6(p.claims)
				}
			}
		}
		dsd, ok, err := SecurityEventDigest(build(t, ev, withA6(nil)))
		require.NoError(t, err)
		require.Equal(t, hsm, ok)
		if hsm {
			require.Equal(t, uccsV2A6, dsd)
		} else {
			require.Nil(t, dsd)
		}
		for _, tc := range []struct {
			name, why string
			mut       func(string, *parts)
		}{
			{"a not CBOR", "CoSWID: ", content(func([]byte) []byte { return []byte{0x1C} })},
			{"b truncated CBOR", "CoSWID: ", content(func(v []byte) []byte { return v[:len(v)-1] })},
			{"c CBOR not a map", "CoSWID is not a map", content(func([]byte) []byte { return []byte{0x81, 0x00} })},
			{"d map without evidence", "no evidence map (3)", func(layer string, p *parts) {
				if layer == "coswid" {
					p.coswid = without(3)(p.coswid)
				}
			}},
		} {
			name := tc.name
			if hsm {
				name += "/a6"
			}
			t.Run(name, func(t *testing.T) {
				uccs := build(t, ev, withA6(tc.mut))
				dsd, ok, err := SecurityEventDigest(uccs)
				var ee *EvidenceError
				require.ErrorAs(t, err, &ee)
				require.ErrorContains(t, err, "without oemid (258) and hwmodel (259)")
				require.ErrorContains(t, err, tc.why)
				require.False(t, ok)
				require.Nil(t, dsd)
				out, err := ApplicationEvidence(uccs)
				require.ErrorAs(t, err, &ee)
				require.ErrorContains(t, err, tc.why)
				require.Equal(t, [ApplicationEvidenceLen]byte{}, out)
			})
		}
	}
}

// One case per refusal, each uccsV2 with its submods or eat_profile changed.
// ApplicationEvidence refuses the same bytes: a claims set is read whole.
func TestSecurityEventDigestRefusesAMalformedSubmods(t *testing.T) {
	a6 := []byte{0x62, 'a', '6'}
	entry := func(e ...byte) []byte { return append(append([]byte{0xA1}, a6...), e...) }
	digest := uccsV2A6[4:]
	bstr := func(b []byte) []byte { return append(encHead(2, uint64(len(b))), b...) }
	cases := []struct {
		name             string
		profile, submods []byte
	}{
		{"submods not a map", nil, []byte{0x80}},
		{"submods empty", nil, []byte{0xA0}},
		{"submods key an unsigned", nil, append([]byte{0xA1, 0x00}, uccsV2A6...)},
		{"submods key not a6", nil, append([]byte{0xA1, 0x62, 'a', '7'}, uccsV2A6...)},
		{"submods a6 twice", nil, append(append(append(append([]byte{0xA2}, a6...), uccsV2A6...), a6...), uccsV2A6...)},
		{"a6 not an array", nil, entry(bstr(digest)...)},
		{"a6 one entry", nil, entry(0x81, 0x2F)},
		{"a6 three entries", nil, entry(append(append([]byte{0x83, 0x2F}, bstr(digest)...), 0x00)...)},
		{"a6 alg -7", nil, entry(append([]byte{0x82, 0x26}, bstr(digest)...)...)},
		{"a6 alg 16", nil, entry(append([]byte{0x82, 0x10}, bstr(digest)...)...)},
		{"a6 alg text", nil, entry(append([]byte{0x82, 0x61, 'x'}, bstr(digest)...)...)},
		{"a6 digest 31 bytes", nil, entry(append([]byte{0x82, 0x2F}, bstr(digest[:31])...)...)},
		{"a6 digest 33 bytes", nil, entry(append([]byte{0x82, 0x2F}, bstr(append(append([]byte{}, digest...), 0))...)...)},
		{"a6 digest text", nil, entry(0x82, 0x2F, 0x61, 'x')},
		{"a6 digest truncated", nil, entry(0x82, 0x2F, 0x58)},
		{"eat_profile not text", []byte{0x00}, nil},
		{"eat_profile another profile", enc("https://example.com/uccs/2"), nil},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			uccs := uccsV2With(t, c.profile, c.submods)
			dsd, ok, err := SecurityEventDigest(uccs)
			var ee *EvidenceError
			require.ErrorAs(t, err, &ee)
			require.ErrorIs(t, err, ErrBadFormat)
			require.False(t, ok)
			require.Nil(t, dsd)
			_, err = ApplicationEvidence(uccs)
			require.ErrorAs(t, err, &ee)
		})
	}
}

// legacyV2 turns build's version-1 claims set into version 2, as
// tfw_uccs_encode_v2 (src/caps/uccs_v2.c) writes it: eat_profile (265) and
// submods (266) {"a6": DSD} between ueid (256) and measurements (273).
func legacyV2(c cmap) cmap {
	return then(insert(265, uccsProfileV2), insert(266, rawCBOR(append([]byte{0xA1, 0x62, 'a', '6'}, uccsV2A6...))))(c)
}

// The version-1 and version-2 sets are closed: each claim and CoSWID item
// tfw_uccs_encode (src/caps/uccs.c), tfw_uccs_encode_v2 (src/caps/uccs_v2.c)
// and coswid() (uccs.c) write is required with its value, and any other is
// refused, by ApplicationEvidence and SecurityEventDigest both. The accepted
// bases are the C vectors: build rebuilds vectors.AppEvWithUccs (version 1)
// and legacyV2 rebuilds uccsV2, WANT_V2 of test/unit/test_uccs_v2.c.
func TestLegacyItems(t *testing.T) {
	evV1 := []byte(vectors.AppEvExample)
	at := func(layer string, f func(cmap) cmap) func(string, *parts) {
		return func(l string, p *parts) {
			switch {
			case l != layer:
			case layer == "claims":
				p.claims = f(p.claims)
			case layer == "coswid":
				p.coswid = f(p.coswid)
			}
		}
	}
	v2 := func(mut func(string, *parts)) func(string, *parts) {
		return func(l string, p *parts) {
			if l == "claims" {
				p.claims = legacyV2(p.claims)
			}
			if mut != nil {
				mut(l, p)
			}
		}
	}
	require.Equal(t, []byte(vectors.AppEvWithUccs), build(t, evV1, nil))
	require.Equal(t, uccsV2, build(t, uccsV2FWHash, v2(nil)))
	for _, uccs := range [][]byte{[]byte(vectors.AppEvWithUccs), uccsV2} {
		_, err := ApplicationEvidence(uccs)
		require.NoError(t, err)
		_, _, err = SecurityEventDigest(uccs)
		require.NoError(t, err)
	}
	swap01 := func(c cmap) cmap { return append(cmap{c[1], c[0]}, c[2:]...) }
	claims := func(f func(cmap) cmap) func(string, *parts) { return at("claims", f) }
	coswid := func(f func(cmap) cmap) func(string, *parts) { return at("coswid", f) }
	type tc struct {
		name, why string
		mut       func(string, *parts)
	}
	// common is each version's cases on its own vector's file item.
	common := func(ev []byte) []tc {
		file := cmap{{7, []any{uint64(1), ev}}, {24, "app"}}
		return []tc{
			{"claims keys reordered", "not in ascending order", claims(swap01)},
			{"eat_nonce (10) missing", "eat_nonce (10)", claims(without(10))},
			{"eat_nonce (10) 31 bytes", "eat_nonce (10)", claims(with(10, make([]byte, 31)))},
			{"eat_nonce (10) text", "eat_nonce (10)", claims(with(10, string(make([]byte, 32))))},
			{"ueid (256) missing", "ueid (256)", claims(without(256))},
			{"ueid (256) EUI type", "ueid (256)", claims(with(256, append([]byte{0x02}, make([]byte, 16)...)))},
			{"ueid (256) 16 bytes", "ueid (256)", claims(with(256, append([]byte{0x01}, make([]byte, 15)...)))},
			{"measurements (273) missing", "no measurements claim (273)", claims(without(273))},
			{"iat (6) added", "claims set: item 6", claims(insert(6, uint64(0)))},
			{"key 999 added", "claims set: item 999", claims(insert(999, uint64(0)))},
			{"CoSWID keys reordered", "not in ascending order", coswid(swap01)},
			{"tag-id (0) missing", "tag-id (0)", coswid(without(0))},
			{"tag-id (0) another UUID", "tag-id (0)", coswid(with(0, make([]byte, 16)))},
			{"software-name (1) missing", "software-name (1)", coswid(without(1))},
			{"software-name (1) another", "software-name (1)", coswid(with(1, "tfx"))},
			{"entity (2) missing", "entity (2) is not", coswid(without(2))},
			{"entity-name (2/31) missing", "entity-name (31)", coswid(with(2, cmap{{33, uint64(1)}}))},
			{"entity-name (2/31) another", "entity-name (31)", coswid(with(2, cmap{{31, "tfx"}, {33, uint64(1)}}))},
			{"role (2/33) missing", "role (33)", coswid(with(2, cmap{{31, "tfw"}}))},
			{"role (2/33) not tag-creator", "role (33)", coswid(with(2, cmap{{31, "tfw"}, {33, uint64(2)}}))},
			{"reg-id (2/32) added", "CoSWID entity (2): item 32", coswid(with(2, cmap{{31, "tfw"}, {32, "example.com"}, {33, uint64(1)}}))},
			{"evidence (3) missing", "no evidence map (3)", coswid(without(3))},
			{"payload (6) beside evidence", "payload (6)", coswid(insert(6, cmap{{17, file}}))},
			{"tag-version (12) missing", "tag-version (12)", coswid(without(12))},
			{"tag-version (12) 1", "tag-version (12)", coswid(with(12, uint64(1)))},
			{"software-version (13) added", "software-version (13)", coswid(insert(13, "0.0.1"))},
			{"lang (15) added", "CoSWID: item 15", coswid(insert(15, "en"))},
		}
	}
	a6 := rawCBOR(append([]byte{0xA1, 0x62, 'a', '6'}, uccsV2A6...))
	for _, version := range []struct {
		name  string
		v2    bool
		ev    []byte
		cases []tc
	}{
		{"v1", false, evV1, append(common(evV1),
			tc{"submods (266) a6 added", `"a6" without eat_profile (265)`, claims(insert(266, a6))},
			tc{"eat_profile (265) added", "eat_profile (265) without submods (266)", claims(insert(265, uccsProfileV2))},
		)},
		{"v2", true, uccsV2FWHash, append(common(uccsV2FWHash),
			tc{"eat_profile (265) missing", `"a6" without eat_profile (265)`, claims(without(265))},
			tc{"submods (266) missing", "eat_profile (265) without submods (266)", claims(without(266))},
		)},
	} {
		for _, c := range version.cases {
			t.Run(version.name+"/"+c.name, func(t *testing.T) {
				mut := c.mut
				if version.v2 {
					mut = v2(c.mut)
				}
				uccs := build(t, version.ev, mut)
				out, err := ApplicationEvidence(uccs)
				var ee *EvidenceError
				require.ErrorAs(t, err, &ee)
				require.ErrorContains(t, err, c.why)
				require.Equal(t, [ApplicationEvidenceLen]byte{}, out)
				dsd, ok, err := SecurityEventDigest(uccs)
				require.ErrorAs(t, err, &ee)
				require.ErrorContains(t, err, "without oemid (258) and hwmodel (259)")
				require.ErrorContains(t, err, c.why)
				require.False(t, ok)
				require.Nil(t, dsd)
			})
		}
	}
}

// uccsVectorsH is the C header that pins the claims sets and certificates
// src/caps writes; the version-3 tests read their bytes from it, not a copy.
const uccsVectorsH = "../../testdata/uccs_vectors.h"

// uccsVector returns the bytes of `#define <name> "..." "..."` in
// testdata/uccs_vectors.h: the C string literals joined, \xNN escapes and
// plain characters both, checked against <name>_LEN where there is one.
func uccsVector(t *testing.T, name string) []byte {
	t.Helper()
	src, err := os.ReadFile(uccsVectorsH)
	require.NoError(t, err)
	lines := strings.Split(string(src), "\n")
	var out []byte
	found := false
	var wantLen int64 = -1
	for i, line := range lines {
		if rest, ok := strings.CutPrefix(line, "#define "+name+"_LEN "); ok {
			wantLen, err = strconv.ParseInt(strings.TrimSuffix(strings.TrimSpace(rest), "u"), 10, 32)
			require.NoError(t, err)
		}
		rest, ok := strings.CutPrefix(line, "#define "+name+" ")
		if !ok || found {
			continue
		}
		found = true
		for j := i; ; j++ {
			text := lines[j]
			if j == i {
				text = rest
			}
			out = append(out, cStringBytes(t, text)...)
			if !strings.HasSuffix(strings.TrimSpace(text), `\`) {
				break
			}
		}
	}
	require.True(t, found, "%s: #define %s not found", uccsVectorsH, name)
	if wantLen >= 0 {
		require.Len(t, out, int(wantLen), "%s: %s is not %s_LEN bytes", uccsVectorsH, name, name)
	}
	return out
}

// cStringBytes returns the bytes of the C string literals on one line.
func cStringBytes(t *testing.T, line string) []byte {
	t.Helper()
	var out []byte
	in := false
	for i := 0; i < len(line); i++ {
		ch := line[i]
		switch {
		case !in:
			in = ch == '"'
		case ch == '"':
			in = false
		case ch == '\\' && i+3 < len(line) && line[i+1] == 'x':
			b, err := strconv.ParseUint(line[i+2:i+4], 16, 8)
			require.NoError(t, err, "bad escape in %q", line)
			out = append(out, byte(b))
			i += 3
		default:
			require.NotEqual(t, byte('\\'), ch, "unexpected escape in %q", line)
			out = append(out, ch)
		}
	}
	return out
}

// v3File is one file-entry of the evidence CoSWID: {7: [1, hash], 24: name}.
func v3File(name string, hash []byte) cmap {
	return cmap{{7, []any{uint64(1), hash}}, {24, name}}
}

// buildV3 encodes a version-3 claims set in the device's key order with the
// vector identity of base (nonce, ueid) and the given oemid, hwmodel and
// evidence file item; tests vary those to reach each refusal.
func buildV3(t *testing.T, oemid, hwmodel, file any) []byte {
	t.Helper()
	return buildV3With(t, oemid, hwmodel, file, nil)
}

// buildV3With is buildV3 with edit applied to the evidence CoSWID's items
// before encoding (nil leaves them as the device writes them).
func buildV3With(t *testing.T, oemid, hwmodel, file any, edit func(cmap) cmap) []byte {
	t.Helper()
	return buildV3Full(t, oemid, hwmodel, file, edit, nil)
}

// buildV3Full is buildV3With with claimsEdit applied to the top-level claims
// before encoding (nil leaves them as the device writes them).
func buildV3Full(t *testing.T, oemid, hwmodel, file any, edit, claimsEdit func(cmap) cmap) []byte {
	t.Helper()
	base := uccsVector(t, "TFWV_UCCS_V3_FW")
	coswid := cmap{
		{0, uccsVector(t, "TFWV_UCCS_V3_TAG_ID")},
		{1, "tfw"},
		{2, cmap{{31, "tfw"}, {33, uint64(1)}}},
		{3, cmap{{17, file}}},
		{12, uint64(0)},
		{13, string(uccsVector(t, "TFWV_UCCS_V3_SWVER"))},
	}
	if edit != nil {
		coswid = edit(coswid)
	}
	claims := cmap{
		{10, base[4:36]},
		{256, base[40:57]},
		{258, oemid},
		{259, hwmodel},
		{273, []any{[]any{uint64(258), enc(coswid)}}},
	}
	if claimsEdit != nil {
		claims = claimsEdit(claims)
	}
	return enc(claims)
}

// v3ClaimsWith is TFWV_UCCS_V3_FW_APP rebuilt with claimsEdit applied to its
// top-level claims.
func v3ClaimsWith(t *testing.T, claimsEdit func(cmap) cmap) []byte {
	t.Helper()
	fw := v3File("fw", uccsVector(t, "TFWV_UCCS_FWHASH"))
	app := v3File("app", uccsVector(t, "TFWV_UCCS_APPHASH"))
	return buildV3Full(t, uint64(29377), uccsVector(t, "TFWV_UCCS_HWMODEL"), []any{fw, app}, nil, claimsEdit)
}

func TestBuildV3MatchesTheVersion3Vectors(t *testing.T) {
	fw := v3File("fw", uccsVector(t, "TFWV_UCCS_FWHASH"))
	app := v3File("app", uccsVector(t, "TFWV_UCCS_APPHASH"))
	hw := uccsVector(t, "TFWV_UCCS_HWMODEL")
	require.Equal(t, uccsVector(t, "TFWV_UCCS_V3_FW"), buildV3(t, uint64(29377), hw, fw))
	require.Equal(t, uccsVector(t, "TFWV_UCCS_V3_FW_APP"), buildV3(t, uint64(29377), hw, []any{fw, app}))
}

func TestDeviceLayersReadsTheVersion3Vectors(t *testing.T) {
	fwHash := [ApplicationEvidenceLen]byte(uccsVector(t, "TFWV_UCCS_FWHASH"))
	appHash := [ApplicationEvidenceLen]byte(uccsVector(t, "TFWV_UCCS_APPHASH"))
	fw := Layer{Name: "fw", Measurement: fwHash}
	app := Layer{Name: "app", Measurement: appHash}
	for _, tc := range []struct {
		vector string
		want   []Layer
	}{
		{"TFWV_UCCS_V3_FW", []Layer{fw}},
		{"TFWV_UCCS_V3_FW_APP", []Layer{fw, app}},
		{"TFWV_UCCS_V3_FW_APP_HSM", []Layer{fw, app}},
	} {
		t.Run(tc.vector, func(t *testing.T) {
			got, err := DeviceLayers(uccsVector(t, tc.vector))
			require.NoError(t, err)
			require.Equal(t, tc.want, got.Layers)
			require.Equal(t, uint64(29377), got.OEMID)
			require.Equal(t, []byte{0x00, 0x02, 0x02}, got.HWModel)
		})
	}
}

func TestDeviceLayersReadsTheVersion3Certificates(t *testing.T) {
	for _, name := range []string{"TFWV_UCCS_V3_FW", "TFWV_UCCS_V3_FW_APP"} {
		uccs, err := AliasUCCS(uccsVector(t, strings.Replace(name, "UCCS", "ALIAS", 1)+"_CERT"))
		require.NoError(t, err, name)
		require.Equal(t, uccsVector(t, name), uccs, name)
		_, err = DeviceLayers(uccs)
		require.NoError(t, err, name)
	}
}

// TestDeviceLayersReadsTheSecureSide: under TF-M the secure image is a layer of
// its own, last in the set, and its measurement is its own hash and not the
// non-secure image's.
func TestDeviceLayersReadsTheSecureSide(t *testing.T) {
	fw := Layer{Name: "fw", Measurement: [ApplicationEvidenceLen]byte(uccsVector(t, "TFWV_UCCS_FWHASH"))}
	app := Layer{Name: "app", Measurement: [ApplicationEvidenceLen]byte(uccsVector(t, "TFWV_UCCS_APPHASH"))}
	secure := Layer{Name: "s", Measurement: [ApplicationEvidenceLen]byte(uccsVector(t, "TFWV_UCCS_SHASH"))}
	for _, tc := range []struct {
		vector string
		want   []Layer
	}{
		{"TFWV_UCCS_V3_FW_S", []Layer{fw, secure}},
		{"TFWV_UCCS_V3_FW_APP_S", []Layer{fw, app, secure}},
	} {
		t.Run(tc.vector, func(t *testing.T) {
			got, err := DeviceLayers(uccsVector(t, tc.vector))
			require.NoError(t, err)
			require.Equal(t, tc.want, got.Layers)
		})
	}

	uccs, err := AliasUCCS(uccsVector(t, "TFWV_ALIAS_V3_FW_S_CERT"))
	require.NoError(t, err)
	require.Equal(t, uccsVector(t, "TFWV_UCCS_V3_FW_S"), uccs)
}

func TestDeviceLayersRefusesVersions1And2(t *testing.T) {
	for i, v := range [][]byte{[]byte(vectors.AppEvWithUccs), []byte(vectors.AppEvWithoutUccs), uccsV2} {
		_, err := DeviceLayers(v)
		require.ErrorIs(t, err, ErrBadFormat, "vector %d", i)
		var e *EvidenceError
		require.ErrorAs(t, err, &e, "vector %d", i)
		require.Contains(t, e.Reason, "no oemid (258)", "vector %d", i)
	}
}

// A set with hwmodel (259) but no oemid (258) is an incomplete version-3 set:
// both decoders refuse it, and ApplicationEvidence never reads it as legacy.
func TestHWModelWithoutOEMIDIsVersion3(t *testing.T) {
	uccs := v3ClaimsWith(t, without(258))
	set, err := DeviceLayers(uccs)
	require.ErrorIs(t, err, ErrBadFormat)
	require.ErrorContains(t, err, "no oemid (258) beside hwmodel (259)")
	require.Equal(t, DeviceLayerSet{}, set)
	// Even a bare "app" file, which the legacy decoder would answer.
	bare := buildV3Full(t, uint64(29377), uccsVector(t, "TFWV_UCCS_HWMODEL"),
		v3File("app", uccsVector(t, "TFWV_UCCS_APPHASH")), nil, without(258))
	for _, v := range [][]byte{uccs, bare} {
		ev, err := ApplicationEvidence(v)
		require.ErrorIs(t, err, ErrBadFormat)
		require.ErrorContains(t, err, "no oemid (258) beside hwmodel (259)")
		require.Equal(t, [ApplicationEvidenceLen]byte{}, ev)
	}
}

// A version-3 set declaring the version-2 eat_profile (265) is refused: v3
// carries no profile claim, and v2's names another layout.
func TestVersion3RefusesTheV2Profile(t *testing.T) {
	uccs := v3ClaimsWith(t, func(c cmap) cmap {
		return append(c[:4:4], kv{265, uccsProfileV2}, c[4])
	})
	set, err := DeviceLayers(uccs)
	require.ErrorIs(t, err, ErrBadFormat)
	require.ErrorContains(t, err, "eat_profile (265) on a version-3 set")
	require.Equal(t, DeviceLayerSet{}, set)
	_, err = ApplicationEvidence(uccs)
	require.ErrorContains(t, err, "eat_profile (265) on a version-3 set")
}

// A version-3 set without its challenge or its device identifier, or with
// either in another shape, is refused by both decoders.
func TestVersion3NeedsNonceAndUEID(t *testing.T) {
	base := uccsVector(t, "TFWV_UCCS_V3_FW")
	nonce, ueid := base[4:36], base[40:57]
	require.Equal(t, byte(0x01), ueid[0])
	ueidEUI := append([]byte{0x02}, ueid[1:]...)
	for _, tc := range []struct {
		name string
		edit func(cmap) cmap
		why  string
	}{
		{"no nonce", without(10), "eat_nonce (10)"},
		{"nonce 31 bytes", with(10, nonce[:31]), "eat_nonce (10)"},
		{"nonce 33 bytes", with(10, append(bytes.Clone(nonce), 0)), "eat_nonce (10)"},
		{"nonce text", with(10, string(nonce)), "eat_nonce (10)"},
		{"no ueid", without(256), "ueid (256)"},
		{"ueid 16 bytes", with(256, ueid[:16]), "ueid (256)"},
		{"ueid 18 bytes", with(256, append(bytes.Clone(ueid), 0)), "ueid (256)"},
		{"ueid empty", with(256, []byte{}), "ueid (256)"},
		{"ueid EUI type", with(256, ueidEUI), "ueid (256)"},
		{"ueid unsigned", with(256, uint64(1)), "ueid (256)"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			uccs := v3ClaimsWith(t, tc.edit)
			set, err := DeviceLayers(uccs)
			require.ErrorIs(t, err, ErrBadFormat)
			require.ErrorContains(t, err, tc.why)
			require.Equal(t, DeviceLayerSet{}, set)
			ev, err := ApplicationEvidence(uccs)
			require.ErrorContains(t, err, tc.why)
			require.Equal(t, [ApplicationEvidenceLen]byte{}, ev)
		})
	}
}

// The claims set's own keys out of order are refused on the version-3 path
// by every reader, as the CoSWID's are (TestDeviceLayersRefusals).
func TestVersion3RefusesUnorderedClaims(t *testing.T) {
	for name, edit := range map[string]func(cmap) cmap{
		"ueid before nonce":    func(c cmap) cmap { return append(cmap{c[1], c[0]}, c[2:]...) },
		"hwmodel before oemid": func(c cmap) cmap { return cmap{c[0], c[1], c[3], c[2], c[4]} },
		"measurements first":   func(c cmap) cmap { return append(cmap{c[4]}, c[:4]...) },
	} {
		uccs := v3ClaimsWith(t, edit)
		set, err := DeviceLayers(uccs)
		require.ErrorContains(t, err, "not in ascending order", name)
		require.Equal(t, DeviceLayerSet{}, set, name)
		_, err = ApplicationEvidence(uccs)
		require.ErrorContains(t, err, "not in ascending order", name)
		_, _, err = SecurityEventDigest(uccs)
		require.ErrorContains(t, err, "not in ascending order", name)
	}
}

// hwmodel is handed back as the device wrote it: a board number whose two
// bytes differ (0x0102) and every tier byte, the profile's listed or not
// (a tier the profile does not list for a board is go-xkms's to appraise).
func TestDeviceLayersHWModelAnswered(t *testing.T) {
	fw := v3File("fw", uccsVector(t, "TFWV_UCCS_FWHASH"))
	for _, hw := range [][]byte{{0x01, 0x02, 0x04}, {0x00, 0x01, 0x01}, {0xFF, 0xFF, 0x00}, {0x00, 0x0E, 0xFF}} {
		got, err := DeviceLayers(buildV3(t, uint64(29377), hw, fw))
		require.NoError(t, err)
		require.Equal(t, hw, got.HWModel)
	}
}

func TestDeviceLayersRefusals(t *testing.T) {
	fwHash := uccsVector(t, "TFWV_UCCS_FWHASH")
	hw := uccsVector(t, "TFWV_UCCS_HWMODEL")
	fw := v3File("fw", fwHash)
	pen := uint64(29377)
	for _, tc := range []struct {
		name string
		uccs []byte
		why  string
	}{
		{"oemid a byte string", buildV3(t, []byte{0x72, 0xC1}, hw, fw), "oemid (258) is not an unsigned integer"},
		{"hwmodel empty", buildV3(t, pen, []byte{}, fw), "hwmodel (259)"},
		{"hwmodel text", buildV3(t, pen, "tfw-test", fw), "hwmodel (259)"},
		{"hwmodel 33 bytes", buildV3(t, pen, make([]byte, 33), fw), "hwmodel (259)"},
		{"array of one file", buildV3(t, pen, hw, []any{fw}), "fewer than two entries"},
		{"file not an entry", buildV3(t, pen, hw, uint64(1)), "neither a file-entry"},
		{"duplicate layer", buildV3(t, pen, hw, []any{fw, fw}), `layer "fw" appears twice`},
		{"empty name", buildV3(t, pen, hw, v3File("", fwHash)), "file 0: not exactly"},
		{"extra item", buildV3(t, pen, hw, cmap{{7, []any{uint64(1), fwHash}}, {24, "fw"}, {25, uint64(0)}}), "file 0: not exactly"},
		{"sha-384 id", buildV3(t, pen, hw, cmap{{7, []any{uint64(7), fwHash}}, {24, "fw"}}), "file 0: hash-alg-id"},
		{"short hash", buildV3(t, pen, hw, []any{fw, v3File("app", fwHash[:31])}), "file 1: hash-value is not 32 bytes"},
		{"three-entry hash", buildV3(t, pen, hw, cmap{{7, []any{uint64(1), fwHash, uint64(0)}}, {24, "fw"}}), "file 0: hash is not"},
		{"oemid another PEN", buildV3(t, uint64(29378), hw, fw), "oemid (258) is 29378, not PEN 29377"},
		{"oemid zero", buildV3(t, uint64(0), hw, fw), "not PEN 29377"},
		{"hwmodel 2 bytes", buildV3(t, pen, hw[:2], fw), "hwmodel (259) is not a byte string of exactly 3 bytes"},
		{"hwmodel 4 bytes", buildV3(t, pen, append(bytes.Clone(hw), 0), fw), "hwmodel (259) is not a byte string of exactly 3 bytes"},
		{"hwmodel 8 bytes, the old working value", buildV3(t, pen, []byte("tfw\x00\x02\x02\x00\x00"), fw), "hwmodel (259) is not a byte string of exactly 3 bytes"},
		{"hwmodel board 0", buildV3(t, pen, []byte{0x00, 0x00, 0x02}, fw), "hwmodel (259) names board number 0, which go-xkms reserves"},
		{"app only", buildV3(t, pen, hw, v3File("app", fwHash)), `no "fw" layer`},
		{"app and boot, no fw", buildV3(t, pen, hw, []any{v3File("boot", fwHash), v3File("app", fwHash)}), `no "fw" layer`},
		{"empty file array", buildV3(t, pen, hw, []any{}), "fewer than two entries"},
		{"no tag-id", buildV3With(t, pen, hw, fw, without(0)), "tag-id (0)"},
		{"tag-id 15 bytes", buildV3With(t, pen, hw, fw, with(0, make([]byte, 15))), "tag-id (0)"},
		{"tag-id text", buildV3With(t, pen, hw, fw, with(0, "0123456789abcdef")), "tag-id (0)"},
		{"no tag-version", buildV3With(t, pen, hw, fw, without(12)), "tag-version (12)"},
		{"tag-version text", buildV3With(t, pen, hw, fw, with(12, "0")), "tag-version (12)"},
		{"no software-name", buildV3With(t, pen, hw, fw, without(1)), "software-name (1)"},
		{"empty software-name", buildV3With(t, pen, hw, fw, with(1, "")), "software-name (1)"},
		{"no entity", buildV3With(t, pen, hw, fw, without(2)), "entity (2) is not"},
		{"entity text", buildV3With(t, pen, hw, fw, with(2, "tfw")), "entity (2) is not"},
		{"entity no name", buildV3With(t, pen, hw, fw, with(2, cmap{{33, uint64(1)}})), "entity-name (31)"},
		{"entity no role", buildV3With(t, pen, hw, fw, with(2, cmap{{31, "tfw"}})), "role (33)"},
		{"entity other role", buildV3With(t, pen, hw, fw, with(2, cmap{{31, "tfw"}, {33, uint64(2)}})), "role (33)"},
		{"no software-version", buildV3With(t, pen, hw, fw, without(13)), "software-version (13)"},
		{"empty software-version", buildV3With(t, pen, hw, fw, with(13, "")), "software-version (13)"},
		{"evidence only", buildV3With(t, pen, hw, fw, func(c cmap) cmap { return cmap{c[3]} }), "tag-id (0)"},
		{"no file item", buildV3With(t, pen, hw, fw, with(3, cmap{{18, fw}})), "not exactly a file item (17)"},
		{"file beside another item", buildV3With(t, pen, hw, fw, with(3, cmap{{17, fw}, {18, uint64(0)}})), "not exactly a file item (17)"},
		{"file text", buildV3(t, pen, hw, "fw"), "neither a file-entry"},
		{"evidence not a map", buildV3With(t, pen, hw, fw, with(3, uint64(0))), "no evidence map (3)"},
		{"file keys reordered", buildV3(t, pen, hw, cmap{{24, "fw"}, {7, []any{uint64(1), fwHash}}}), "not in ascending order"},
		{"second file's keys reordered", buildV3(t, pen, hw, []any{fw, cmap{{24, "app"}, {7, []any{uint64(1), fwHash}}}}), "not in ascending order"},
		{"CoSWID keys reordered", buildV3With(t, pen, hw, fw, func(c cmap) cmap {
			return append(cmap{c[1], c[0]}, c[2:]...)
		}), "not in ascending order"},
		{"entity keys reordered", buildV3With(t, pen, hw, fw, with(2, cmap{{33, uint64(1)}, {31, "tfw"}})), "not in ascending order"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			set, err := DeviceLayers(tc.uccs)
			// All or nothing: a refusal carries no root and no layer.
			require.Equal(t, DeviceLayerSet{}, set)
			require.ErrorIs(t, err, ErrBadFormat)
			var e *EvidenceError
			require.ErrorAs(t, err, &e)
			require.Contains(t, e.Reason, tc.why)
		})
	}
}

// without drops CoSWID item k; with replaces its value.
func without(k uint64) func(cmap) cmap {
	return func(c cmap) cmap {
		out := cmap{}
		for _, e := range c {
			if e.k != k {
				out = append(out, e)
			}
		}
		return out
	}
}

func with(k uint64, v any) func(cmap) cmap {
	return func(c cmap) cmap {
		out := append(cmap{}, c...)
		for i := range out {
			if out[i].k == k {
				out[i].v = v
			}
		}
		return out
	}
}

func TestApplicationEvidenceOnVersion3(t *testing.T) {
	appHash := uccsVector(t, "TFWV_UCCS_APPHASH")
	for _, name := range []string{"TFWV_UCCS_V3_FW_APP", "TFWV_UCCS_V3_FW_APP_HSM"} {
		ev, err := ApplicationEvidence(uccsVector(t, name))
		require.NoError(t, err, name)
		require.Equal(t, appHash, ev[:], name)
	}
	// No application: version 3 never answers the firmware's hash as "app".
	_, err := ApplicationEvidence(uccsVector(t, "TFWV_UCCS_V3_FW"))
	require.ErrorIs(t, err, ErrBadFormat)
	require.ErrorContains(t, err, `no "app" layer`)
	// An incomplete set is refused, never answered in part.
	hw := uccsVector(t, "TFWV_UCCS_HWMODEL")
	for name, uccs := range map[string][]byte{
		"app only":            buildV3(t, uint64(29377), hw, v3File("app", appHash)),
		"empty file array":    buildV3(t, uint64(29377), hw, []any{}),
		"another PEN":         buildV3(t, uint64(1), hw, []any{v3File("fw", appHash), v3File("app", appHash)}),
		"no software-version": buildV3With(t, uint64(29377), hw, []any{v3File("fw", appHash), v3File("app", appHash)}, without(13)),
	} {
		ev, err := ApplicationEvidence(uccs)
		require.ErrorIs(t, err, ErrBadFormat, name)
		var e *EvidenceError
		require.ErrorAs(t, err, &e, name)
		require.Equal(t, [ApplicationEvidenceLen]byte{}, ev, name)
	}
}

func TestSecurityEventDigestOnVersion3(t *testing.T) {
	dsd, ok, err := SecurityEventDigest(uccsVector(t, "TFWV_UCCS_V3_FW_APP_HSM"))
	require.NoError(t, err)
	require.True(t, ok)
	require.Equal(t, uccsV2A6, dsd)
	for _, name := range []string{"TFWV_UCCS_V3_FW", "TFWV_UCCS_V3_FW_APP"} {
		dsd, ok, err := SecurityEventDigest(uccsVector(t, name))
		require.NoError(t, err, name)
		require.False(t, ok, name)
		require.Nil(t, dsd, name)
	}
}

// The record's digest read from the certificate a device answers with, not
// from the claims set alone.
func TestSecurityEventDigestReadsAVersion3Certificate(t *testing.T) {
	for _, tc := range []struct {
		set  string
		want []byte
	}{
		{"V3_FW_HSM", uccsV2A6},
		{"V3_FW_APP_HSM", uccsV2A6},
		{"V3_FW", nil},
		{"V3_FW_APP", nil},
	} {
		uccs, err := AliasUCCS(uccsVector(t, "TFWV_ALIAS_"+tc.set+"_CERT"))
		require.NoError(t, err, tc.set)
		require.Equal(t, uccsVector(t, "TFWV_UCCS_"+tc.set), uccs, tc.set)
		dsd, ok, err := SecurityEventDigest(uccs)
		require.NoError(t, err, tc.set)
		require.Equal(t, tc.want != nil, ok, tc.set)
		if tc.want == nil {
			require.Nil(t, dsd, tc.set)
			continue
		}
		require.Equal(t, tc.want, dsd, tc.set)
	}
}

// SecurityEventDigest reads a version-3 set whole: a malformed layer set is
// refused with or without submods, never answered with a digest or its
// absence, while a valid firmware-only set answers without "app".
func TestSecurityEventDigestRefusesMalformedVersion3(t *testing.T) {
	hw := uccsVector(t, "TFWV_UCCS_HWMODEL")
	fw := v3File("fw", uccsVector(t, "TFWV_UCCS_FWHASH"))
	hsm := func(c cmap) cmap {
		submods := rawCBOR(append([]byte{0xA1, 0x62, 'a', '6'}, uccsV2A6...))
		return append(c[:4:4], kv{266, submods}, c[4])
	}
	dsd, ok, err := SecurityEventDigest(buildV3Full(t, uint64(29377), hw, fw, nil, hsm))
	require.NoError(t, err)
	require.True(t, ok)
	require.Equal(t, uccsV2A6, dsd)
	for _, tc := range []struct {
		name, why string
		file      any
		claims    func(cmap) cmap
	}{
		{"hsm, empty file array", "fewer than two entries", []any{}, hsm},
		{"empty file array", "fewer than two entries", []any{}, nil},
		{"hsm, app only", `no "fw" layer`, v3File("app", uccsVector(t, "TFWV_UCCS_APPHASH")), hsm},
		{"hsm, no nonce", "eat_nonce (10)", fw, func(c cmap) cmap { return without(10)(hsm(c)) }},
	} {
		t.Run(tc.name, func(t *testing.T) {
			dsd, ok, err := SecurityEventDigest(buildV3Full(t, uint64(29377), hw, tc.file, nil, tc.claims))
			require.ErrorIs(t, err, ErrBadFormat)
			require.ErrorContains(t, err, tc.why)
			require.False(t, ok)
			require.Nil(t, dsd)
		})
	}
}

// insert puts k: v into a claims set or CoSWID at its ascending place.
func insert(k uint64, v any) func(cmap) cmap {
	return func(c cmap) cmap {
		out := cmap{}
		done := false
		for _, e := range c {
			if !done && e.k > k {
				out = append(out, kv{k, v})
				done = true
			}
			out = append(out, e)
		}
		if !done {
			out = append(out, kv{k, v})
		}
		return out
	}
}

func then(fs ...func(cmap) cmap) func(cmap) cmap {
	return func(c cmap) cmap {
		for _, f := range fs {
			if f != nil {
				c = f(c)
			}
		}
		return c
	}
}

// A claims set longer than the firmware's 16-bit length (uccsClaimsMax) is
// refused before it is decoded: here its measurement tag is a byte string
// that brings it exactly to the limit, then one byte past it.
func TestClaimsSetSizeBound(t *testing.T) {
	sized := func(n int) []byte {
		return v3ClaimsWith(t, with(273, []any{[]any{uint64(258), make([]byte, n)}}))
	}
	why := "longer than the 65535 the device writes"
	// The envelope around the payload: both payloads below stay under
	// 65,536 bytes, so their byte-string heads, and the envelope, are the
	// same length.
	envelope := len(sized(uccsClaimsMax)) - uccsClaimsMax
	at := sized(uccsClaimsMax - envelope)
	require.Len(t, at, uccsClaimsMax)
	_, err := readClaims(at)
	require.NoError(t, err)
	_, _, err = SecurityEventDigest(at)
	require.Error(t, err) // the tag is not a CoSWID, but the size passes
	require.NotContains(t, err.Error(), why)

	over := sized(uccsClaimsMax - envelope + 1)
	require.Len(t, over, uccsClaimsMax+1)
	_, err = readClaims(over)
	requireV3Refusal(t, err, why)
	ev, err := ApplicationEvidence(over)
	requireV3Refusal(t, err, why)
	require.Equal(t, [ApplicationEvidenceLen]byte{}, ev)
	dsd, present, err := SecurityEventDigest(over)
	requireV3Refusal(t, err, why)
	require.False(t, present)
	require.Nil(t, dsd)
	set, err := DeviceLayers(over)
	requireV3Refusal(t, err, why)
	require.Equal(t, DeviceLayerSet{}, set)
}

// TestVersion3Items is the table of docs/plans/1555.md, slice 4, row for
// row: every item of the version-3 claims set, required, optional or
// forbidden, through DeviceLayers and SecurityEventDigest, each case with
// and without the HSM's submods "a6". A required item has a missing and a
// wrong-shape case, a forbidden one a present case. dl and sed are the
// refusal each function gives ("" = answered).
func TestVersion3Items(t *testing.T) {
	fwHash := uccsVector(t, "TFWV_UCCS_FWHASH")
	appHash := uccsVector(t, "TFWV_UCCS_APPHASH")
	hw := uccsVector(t, "TFWV_UCCS_HWMODEL")
	fw, app := v3File("fw", fwHash), v3File("app", appHash)
	a6 := insert(266, rawCBOR(append([]byte{0xA1, 0x62, 'a', '6'}, uccsV2A6...)))
	swap01 := func(c cmap) cmap { return append(cmap{c[1], c[0]}, c[2:]...) }
	evidence := func(items cmap) func(cmap) cmap { return with(3, items) }
	type row struct {
		item, name string
		file       any
		coswid     func(cmap) cmap
		claims     func(cmap) cmap
		dl, sed    string
		noA6       bool // the case is a submods; no second one
	}
	both := func(item, name string, file any, coswid, claims func(cmap) cmap, why string) row {
		return row{item: item, name: name, file: file, coswid: coswid, claims: claims, dl: why, sed: why}
	}
	ok := func(item, name string, file any) row { return both(item, name, file, nil, nil, "") }
	unordered := "not in ascending order"
	rows := []row{
		// The claims set.
		both("claims set", "keys reordered", fw, nil, swap01, unordered),
		both("eat_nonce (10)", "missing", fw, nil, without(10), "eat_nonce (10)"),
		both("eat_nonce (10)", "31 bytes", fw, nil, with(10, make([]byte, 31)), "eat_nonce (10)"),
		both("eat_nonce (10)", "text", fw, nil, with(10, string(make([]byte, 32))), "eat_nonce (10)"),
		both("ueid (256)", "missing", fw, nil, without(256), "ueid (256)"),
		both("ueid (256)", "EUI type", fw, nil, with(256, append([]byte{0x02}, make([]byte, 16)...)), "ueid (256)"),
		both("ueid (256)", "16 bytes", fw, nil, with(256, append([]byte{0x01}, make([]byte, 15)...)), "ueid (256)"),
		both("oemid (258)", "missing", fw, nil, without(258), "no oemid (258) beside hwmodel (259)"),
		both("oemid (258)", "byte string", fw, nil, with(258, []byte{0x72, 0xC1}), "oemid (258) is not an unsigned integer"),
		both("oemid (258)", "another PEN", fw, nil, with(258, uint64(29378)), "not PEN 29377"),
		both("hwmodel (259)", "missing", fw, nil, without(259), "hwmodel (259)"),
		both("hwmodel (259)", "2 bytes", fw, nil, with(259, hw[:2]), "hwmodel (259)"),
		both("hwmodel (259)", "4 bytes", fw, nil, with(259, append(bytes.Clone(hw), 0)), "hwmodel (259)"),
		both("hwmodel (259)", "8 bytes", fw, nil, with(259, make([]byte, 8)), "hwmodel (259)"),
		both("hwmodel (259)", "board 0", fw, nil, with(259, []byte{0x00, 0x00, 0x04}), "board number 0"),
		both("hwmodel (259)", "text", fw, nil, with(259, "tfw-test"), "hwmodel (259)"),
		both("eat_profile (265)", "present", fw, nil, insert(265, uccsProfileV2), "eat_profile (265)"),
		{item: "submods (266)", name: "a6 short", file: fw, noA6: true,
			claims: insert(266, rawCBOR([]byte{0xA1, 0x62, 'a', '6', 0x82, 0x2F, 0x41, 0x00})),
			dl:     "submods (266)", sed: "submods (266)"},
		{item: "submods (266)", name: "two entries", file: fw, noA6: true,
			claims: insert(266, cmap{{0, uint64(0)}, {1, uint64(0)}}),
			dl:     "submods (266)", sed: "submods (266)"},
		both("measurements (273)", "missing", fw, nil, without(273), "no measurements claim (273)"),
		both("measurements (273)", "two entries", fw, nil, func(c cmap) cmap {
			m := c[len(c)-1].v.([]any)
			return with(273, []any{m[0], m[0]})(c)
		}, "not exactly one entry"),
		both("measurements (273)", "content type 257", fw, nil, func(c cmap) cmap {
			m := c[len(c)-1].v.([]any)[0].([]any)
			return with(273, []any{[]any{uint64(257), m[1]}})(c)
		}, "content type is not 258"),
		both("measurements (273)", "content an integer", fw, nil,
			with(273, []any{[]any{uint64(258), uint64(0)}}), "not a byte string"),
		both("any other claim", "iat (6)", fw, nil, insert(6, uint64(0)), "claims set: item 6"),
		both("any other claim", "key 999", fw, nil, insert(999, uint64(0)), "claims set: item 999"),
		// The evidence CoSWID.
		both("CoSWID", "keys reordered", fw, swap01, nil, unordered),
		both("tag-id (0)", "missing", fw, without(0), nil, "tag-id (0)"),
		both("tag-id (0)", "15 bytes", fw, with(0, make([]byte, 15)), nil, "tag-id (0)"),
		both("software-name (1)", "missing", fw, without(1), nil, "software-name (1)"),
		both("software-name (1)", "empty", fw, with(1, ""), nil, "software-name (1)"),
		both("software-name (1)", "not tfw", fw, with(1, "tfx"), nil, `CoSWID software-name (1) is not "tfw"`),
		both("entity (2)", "missing", fw, without(2), nil, "entity (2) is not"),
		both("entity (2)", "text", fw, with(2, "tfw"), nil, "entity (2) is not"),
		both("entity-name (2/31)", "missing", fw, with(2, cmap{{33, uint64(1)}}), nil, "entity-name (31)"),
		both("entity-name (2/31)", "empty", fw, with(2, cmap{{31, ""}, {33, uint64(1)}}), nil, "entity-name (31)"),
		both("entity-name (2/31)", "not tfw", fw, with(2, cmap{{31, "tfx"}, {33, uint64(1)}}), nil, `CoSWID entity (2) entity-name (31) is not "tfw"`),
		both("role (2/33)", "missing", fw, with(2, cmap{{31, "tfw"}}), nil, "role (33)"),
		both("role (2/33)", "not tag-creator", fw, with(2, cmap{{31, "tfw"}, {33, uint64(2)}}), nil, "role (33)"),
		both("entity: any other item", "reg-id (32)", fw, with(2, cmap{{31, "tfw"}, {32, "example.com"}, {33, uint64(1)}}), nil, "CoSWID entity (2): item 32"),
		both("entity: any other item", "keys reordered", fw, with(2, cmap{{33, uint64(1)}, {31, "tfw"}}), nil, unordered),
		both("evidence (3)", "missing", fw, without(3), nil, "no evidence map (3)"),
		both("evidence (3)", "not a map", fw, with(3, uint64(0)), nil, "no evidence map (3)"),
		both("payload (6)", "beside evidence (3)", fw, insert(6, cmap{{17, fw}}), nil, "payload (6)"),
		both("payload (6)", "in place of evidence (3)", fw, then(without(3), insert(6, cmap{{17, fw}})), nil, "payload (6)"),
		both("tag-version (12)", "missing", fw, without(12), nil, "tag-version (12)"),
		both("tag-version (12)", "text", fw, with(12, "0"), nil, "tag-version (12)"),
		both("tag-version (12)", "1", fw, with(12, uint64(1)), nil, "CoSWID tag-version (12) is not 0"),
		both("software-version (13)", "missing", fw, without(13), nil, "software-version (13)"),
		both("software-version (13)", "empty", fw, with(13, ""), nil, "software-version (13)"),
		{item: "software-version (13)", name: "255 bytes", file: fw, coswid: with(13, strings.Repeat("1", 255))},
		both("software-version (13)", "256 bytes", fw, with(13, strings.Repeat("1", 256)), nil, "CoSWID software-version (13) is not text of 1 to 255 bytes"),
		both("CoSWID: any other item", "media (10)", fw, insert(10, "text/html"), nil, "CoSWID: item 10"),
		both("CoSWID: any other item", "lang (15)", fw, insert(15, "en"), nil, "CoSWID: item 15"),
		// The evidence map and its files.
		both("file (3/17)", "missing", fw, evidence(cmap{{18, fw}}), nil, "not exactly a file item (17)"),
		both("file (3/17)", "text", "fw", nil, nil, "neither a file-entry"),
		both("file (3/17)", "array of one", []any{fw}, nil, nil, "fewer than two entries"),
		both("file (3/17)", "empty array", []any{}, nil, nil, "fewer than two entries"),
		both("evidence: any other item", "beside file", fw, evidence(cmap{{17, fw}, {18, uint64(0)}}), nil, "not exactly a file item (17)"),
		both("hash (17/7)", "missing", cmap{{24, "fw"}}, nil, nil, "file 0: not exactly"),
		both("hash (17/7)", "sha-384 id", cmap{{7, []any{uint64(7), fwHash}}, {24, "fw"}}, nil, nil, "file 0: hash-alg-id"),
		both("hash (17/7)", "31 bytes", []any{fw, v3File("app", fwHash[:31])}, nil, nil, "file 1: hash-value is not 32 bytes"),
		both("hash (17/7)", "three entries", cmap{{7, []any{uint64(1), fwHash, uint64(0)}}, {24, "fw"}}, nil, nil, "file 0: hash is not"),
		both("fs-name (17/24)", "missing", cmap{{7, []any{uint64(1), fwHash}}}, nil, nil, "file 0: not exactly"),
		both("fs-name (17/24)", "empty", v3File("", fwHash), nil, nil, "file 0: not exactly"),
		both("fs-name (17/24)", "a name the ADR does not fix", []any{fw, v3File("bl2", fwHash)}, nil, nil, `file 1: fs-name (24) "bl2" is not a layer the ADR names`),
		both("file entry: any other item", "size (20)", cmap{{7, []any{uint64(1), fwHash}}, {20, uint64(0)}, {24, "fw"}}, nil, nil, "file 0: not exactly"),
		both("file entry: any other item", "keys reordered", cmap{{24, "fw"}, {7, []any{uint64(1), fwHash}}}, nil, nil, unordered),
		// The layers.
		ok(`layer "fw"`, "fw only", fw),
		both(`layer "fw"`, "missing", app, nil, nil, `no "fw" layer`),
		ok(`layer "app"`, "fw and app", []any{fw, app}),
		both("each layer once", "fw twice", []any{fw, fw}, nil, nil, `layer "fw" appears twice`),
	}
	pen := uint64(29377)
	for _, r := range rows {
		for _, hsm := range []bool{false, true} {
			if hsm && r.noA6 {
				continue
			}
			name := r.item + "/" + r.name
			claims := r.claims
			if hsm {
				name += "/a6"
				claims = then(r.claims, a6)
			}
			t.Run(name, func(t *testing.T) {
				uccs := buildV3Full(t, pen, hw, r.file, r.coswid, claims)
				set, err := DeviceLayers(uccs)
				if r.dl == "" {
					require.NoError(t, err)
					require.Equal(t, pen, set.OEMID)
					require.Equal(t, layerFW, set.Layers[0].Name)
				} else {
					requireV3Refusal(t, err, r.dl)
					require.Equal(t, DeviceLayerSet{}, set)
				}
				dsd, present, err := SecurityEventDigest(uccs)
				if r.sed == "" {
					require.NoError(t, err)
					require.Equal(t, hsm, present)
					if hsm {
						require.Equal(t, uccsV2A6, dsd)
					} else {
						require.Nil(t, dsd)
					}
					return
				}
				requireV3Refusal(t, err, r.sed)
				require.False(t, present)
				require.Nil(t, dsd)
			})
		}
	}
}

// One set carries every layer name the ADR fixes (layerNames), each with its
// own measurement: DeviceLayers answers all of them, names and measurements in
// the order the device wrote them, and SecurityEventDigest accepts the set.
func TestVersion3EveryLayerName(t *testing.T) {
	hw := uccsVector(t, "TFWV_UCCS_HWMODEL")
	var files []any
	var want []Layer
	for i, name := range []string{"boot", "fw", "app", "s", "m7", "ta"} {
		var m [ApplicationEvidenceLen]byte
		for j := range m {
			m[j] = byte(i + 1)
		}
		files = append(files, v3File(name, m[:]))
		want = append(want, Layer{Name: name, Measurement: m})
	}
	require.ElementsMatch(t, layerNames, []string{"boot", "fw", "app", "s", "m7", "ta"})
	uccs := buildV3(t, uint64(29377), hw, files)
	set, err := DeviceLayers(uccs)
	require.NoError(t, err)
	require.Equal(t, DeviceLayerSet{Layers: want, OEMID: 29377, HWModel: hw}, set)
	dsd, present, err := SecurityEventDigest(uccs)
	require.NoError(t, err)
	require.False(t, present)
	require.Nil(t, dsd)
}

// A set without oemid (258) and hwmodel (259) is version 1 or 2, and its
// evidence is exactly one "app" file: each case starts from the valid
// version-1 and version-2 vector, changes only the file item (17), and is
// refused on the file's shape, the reason exactly, by ApplicationEvidence and
// SecurityEventDigest both.
func TestRootlessFileShape(t *testing.T) {
	const notOneFile = "evidence is not exactly one file (17)"
	const notApp = `file is not exactly fs-name (24) "app" and a hash (7)`
	for _, version := range []struct {
		name  string
		ev    []byte
		claim func(cmap) cmap
		valid []byte
	}{
		{"v1", []byte(vectors.AppEvExample), func(c cmap) cmap { return c }, []byte(vectors.AppEvWithUccs)},
		{"v2", uccsV2FWHash, legacyV2, uccsV2},
	} {
		appFile := cmap{{7, []any{uint64(1), version.ev}}, {24, "app"}}
		fwFile := cmap{{7, []any{uint64(1), version.ev}}, {24, "fw"}}
		vector := func(file any) []byte {
			return build(t, version.ev, func(l string, p *parts) {
				switch {
				case l == "evidence" && file != nil:
					p.evidence = with(17, file)(p.evidence)
				case l == "claims":
					p.claims = version.claim(p.claims)
				}
			})
		}
		require.Equal(t, version.valid, vector(nil), version.name)
		for _, tc := range []struct {
			name string
			file any
			why  string
		}{
			{"file array of fw and app", []any{fwFile, appFile}, notOneFile},
			{"file array of app alone", []any{appFile}, notOneFile},
			{"one fw file", fwFile, notApp},
		} {
			t.Run(version.name+"/"+tc.name, func(t *testing.T) {
				uccs := vector(tc.file)
				var ee *EvidenceError
				out, err := ApplicationEvidence(uccs)
				require.ErrorAs(t, err, &ee)
				require.Equal(t, tc.why, ee.Reason)
				require.Equal(t, [ApplicationEvidenceLen]byte{}, out)
				dsd, present, err := SecurityEventDigest(uccs)
				require.ErrorAs(t, err, &ee)
				require.Equal(t, "without oemid (258) and hwmodel (259) the set is version 1 or 2, and is not what the device writes: "+tc.why, ee.Reason)
				require.False(t, present)
				require.Nil(t, dsd)
			})
		}
	}
}

func requireV3Refusal(t *testing.T, err error, why string) {
	t.Helper()
	require.ErrorIs(t, err, ErrBadFormat)
	var e *EvidenceError
	require.ErrorAs(t, err, &e)
	require.Contains(t, e.Reason, why)
}
