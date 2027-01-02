// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

// Command vecgen derives the alias certificate vectors of
// testdata/uccs_vectors.h from the header's own inputs and writes them back
// in place (#48). The inputs are the vector identity (TFWV_UCCS_NONCE,
// TFWV_ALIAS_PUBKEY), the claims sets (TFWV_UCCS, TFWV_UCCS_V2 and version 3's four) and the
// stress signature (TFWV_ALIAS_SIG_PAD); everything else about the
// certificates is encoded here, independently of the firmware's template:
//
//   - the TBSCertificate, version 1 and version 2, in minimal DER, its
//     DiceTcbInfo the bytes go-xkms's MarshalTcbInfo returns for the element
//     root (operational flags all clear, vendorInfo RootTypeVendorInfo of
//     the hardware root type);
//   - its SHA-256, and the signature over it by the TEST DeviceID key
//     (private scalar SHA-256("tfwsim-atecc608a TEST DeviceID key v1"),
//     RFC 6979 deterministic, so a rerun writes the same bytes);
//   - the certificate, the certificate with TFWV_ALIAS_SIG_PAD, the two
//     malformed ones, and the version-2 and version-3 (#1555, one per layer
//     set) certificates with version 1's signature bytes.
//
// Each result is checked with crypto/x509 and dice.ParseTcbInfo before it is
// written, and the firmware's C tests pin its templates against the result.
// Only the bytes of the derived #defines change; every comment and every
// input stays as it is. It also rewrites vecAliasCertHex in
// xkms/avr/vectors_test.go. Run it with `make vectors`: it reads and writes only under -root; TestHeaderIsCurrent
// fails when the checked-in files are not what it would write.
package main

import (
	"bytes"
	"crypto"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/sha256"
	"crypto/x509"
	"encoding/asn1"
	"encoding/binary"
	"encoding/hex"
	"errors"
	"flag"
	"fmt"
	"math"
	"math/big"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"

	"github.com/jeremyhahn/go-xkms/pkg/attestation/dice"
)

// deviceIDSeedPreimage is hashed into the TEST DeviceID key's private scalar.
const deviceIDSeedPreimage = "tfwsim-atecc608a TEST DeviceID key v1"

var (
	oidTcbInfo  = asn1.ObjectIdentifier{2, 23, 133, 5, 4, 1}
	oidEvidence = asn1.ObjectIdentifier{2, 23, 133, 5, 4, 6}
)

func main() {
	root := flag.String("root", "..", "the repository root; -header and -mirror name files under it")
	header := flag.String("header", "testdata/uccs_vectors.h", "uccs_vectors.h to rewrite, relative to -root")
	mirror := flag.String("mirror", "xkms/avr/vectors_test.go", "Go mirror of the certificate to rewrite, relative to -root")
	flag.Parse()
	if err := run(*root, *header, *mirror); err != nil {
		fmt.Fprintln(os.Stderr, "vecgen:", err)
		os.Exit(1)
	}
}

func run(rootDir, headerName, mirrorName string) (err error) {
	root, err := os.OpenRoot(rootDir)
	if err != nil {
		return err
	}
	defer func() {
		if cerr := root.Close(); err == nil {
			err = cerr
		}
	}()
	// Both files are read and both replacements prepared before the first
	// write: a mirror that cannot be read or spliced leaves the header as it
	// is. A mirror write that fails after the header write still leaves the
	// two files out of step; run returns that error.
	h, err := readFile(root, headerName)
	if err != nil {
		return err
	}
	m, err := readFile(root, mirrorName)
	if err != nil {
		return err
	}
	v, err := Derive(h)
	if err != nil {
		return err
	}
	out, err := SpliceHeader(h, v)
	if err != nil {
		return err
	}
	mout, err := SpliceMirror(m, v)
	if err != nil {
		return err
	}
	if err := writeFile(root, headerName, out); err != nil {
		return err
	}
	return writeFile(root, mirrorName, mout)
}

// errNotUnderRoot is the error for a name that is absolute or leaves -root.
var errNotUnderRoot = errors.New("not a name under the root")

// localName refuses a name that is absolute or leaves the root's directory
// lexically. It returns the name as given, not cleaned: cleaning
// "link/../f" to "f" would name another file when link is a symlink to a
// subdirectory; os.Root resolves the name component by component, symlinks
// included, and refuses one that escapes.
func localName(name string) (string, error) {
	if !filepath.IsLocal(name) {
		return "", fmt.Errorf("%q: %w", name, errNotUnderRoot)
	}
	return name, nil
}

// readFile reads name under root; os.Root refuses a symlink out of it too.
func readFile(root *os.Root, name string) ([]byte, error) {
	n, err := localName(name)
	if err != nil {
		return nil, err
	}
	return root.ReadFile(n)
}

// fileMode is the mode a file vecgen creates gets; a file it rewrites keeps
// its own (the header and the mirror are checked-in sources, git records
// their mode).
const fileMode = 0o600

// writeFile writes name under root.
func writeFile(root *os.Root, name string, b []byte) error {
	n, err := localName(name)
	if err != nil {
		return err
	}
	return root.WriteFile(n, b, fileMode)
}

// Vectors are the derived values.
type Vectors struct {
	Sig, TBSDigest, Cert, CertPad, BadOuter, BadInner  []byte
	V2TBSDigest, V2Cert                                []byte
	V3FwTBSDigest, V3FwCert, V3AppTBSDigest, V3AppCert []byte
	// The two layer sets in an image that keeps the security-event record.
	V3FwHSMTBSDigest, V3FwHSMCert   []byte
	V3AppHSMTBSDigest, V3AppHSMCert []byte
	// The DICE partition's certificate under TF-M: "fw" and "s".
	V3FwSTBSDigest, V3FwSCert []byte
}

// TestKey is the TEST DeviceID key.
func TestKey() (*ecdsa.PrivateKey, error) {
	d := sha256.Sum256([]byte(deviceIDSeedPreimage))
	return ecdsa.ParseRawPrivateKey(elliptic.P256(), d[:])
}

// Derive computes every derived vector from the header's inputs.
func Derive(h []byte) (v *Vectors, err error) {
	defer func() {
		if r := recover(); r != nil {
			le, ok := r.(lenError)
			if !ok {
				panic(r)
			}
			v, err = nil, le.error
		}
	}()
	in := map[string][]byte{}
	for _, n := range []string{"TFWV_UCCS_NONCE", "TFWV_ALIAS_PUBKEY", "TFWV_ALIAS_SIG_PAD", "TFWV_UCCS", "TFWV_UCCS_V2", "TFWV_UCCS_V3_FW", "TFWV_UCCS_V3_FW_APP",
		"TFWV_UCCS_V3_FW_HSM", "TFWV_UCCS_V3_FW_APP_HSM", "TFWV_UCCS_V3_FW_S"} {
		b, err := defineBytes(h, n)
		if err != nil {
			return nil, err
		}
		in[n] = b
	}
	nonce, pub := in["TFWV_UCCS_NONCE"], in["TFWV_ALIAS_PUBKEY"]

	tcb, err := tcbInfo()
	if err != nil {
		return nil, err
	}
	tbs1 := tbs(nonce, pub, tcb, in["TFWV_UCCS"])
	tbs2 := tbs(nonce, pub, tcb, in["TFWV_UCCS_V2"])

	key, err := TestKey()
	if err != nil {
		return nil, err
	}
	d1 := sha256.Sum256(tbs1)
	der, err := key.Sign(nil, d1[:], crypto.SHA256) // nil rand: RFC 6979
	if err != nil {
		return nil, err
	}
	var rs struct{ R, S *big.Int }
	if _, err := asn1.Unmarshal(der, &rs); err != nil {
		return nil, err
	}
	sig := make([]byte, 64)
	rs.R.FillBytes(sig[:32])
	rs.S.FillBytes(sig[32:])

	v = &Vectors{Sig: sig, TBSDigest: d1[:]}
	v.Cert = cert(tbs1, sig)
	v.CertPad = cert(tbs1, in["TFWV_ALIAS_SIG_PAD"])
	// BAD_OUTER: the TBSCertificate's length, one more.
	v.BadOuter = bytes.Clone(v.Cert)
	v.BadOuter[7]++
	// BAD_INNER: the length of the OCTET STRING that holds the claims set.
	v.BadInner = bytes.Clone(v.Cert)
	v.BadInner[4+len(tbs1)-len(in["TFWV_UCCS"])-1]++
	d2 := sha256.Sum256(tbs2)
	v.V2TBSDigest = d2[:]
	v.V2Cert = cert(tbs2, sig)
	tbs3f := tbs(nonce, pub, tcb, in["TFWV_UCCS_V3_FW"])
	tbs3a := tbs(nonce, pub, tcb, in["TFWV_UCCS_V3_FW_APP"])
	d3f, d3a := sha256.Sum256(tbs3f), sha256.Sum256(tbs3a)
	v.V3FwTBSDigest, v.V3AppTBSDigest = d3f[:], d3a[:]
	v.V3FwCert, v.V3AppCert = cert(tbs3f, sig), cert(tbs3a, sig)
	tbs3fh := tbs(nonce, pub, tcb, in["TFWV_UCCS_V3_FW_HSM"])
	tbs3ah := tbs(nonce, pub, tcb, in["TFWV_UCCS_V3_FW_APP_HSM"])
	d3fh, d3ah := sha256.Sum256(tbs3fh), sha256.Sum256(tbs3ah)
	v.V3FwHSMTBSDigest, v.V3AppHSMTBSDigest = d3fh[:], d3ah[:]
	v.V3FwHSMCert, v.V3AppHSMCert = cert(tbs3fh, sig), cert(tbs3ah, sig)
	tbs3fs := tbs(nonce, pub, tcb, in["TFWV_UCCS_V3_FW_S"])
	d3fs := sha256.Sum256(tbs3fs)
	v.V3FwSTBSDigest, v.V3FwSCert = d3fs[:], cert(tbs3fs, sig)

	if err := check(v, key, tcb, d1[:]); err != nil {
		return nil, err
	}
	return v, nil
}

// tcbInfo is the element root's DiceTcbInfo, as go-xkms encodes it.
func tcbInfo() ([]byte, error) {
	vi, err := dice.RootTypeVendorInfo(dice.RootTypeHardware)
	if err != nil {
		return nil, err
	}
	return dice.MarshalTcbInfo(&dice.TcbInfo{Flags: &dice.OperationalFlags{}, VendorInfo: vi})
}

// check parses what Derive built the way a verifier would.
func check(v *Vectors, key *ecdsa.PrivateKey, tcb, digest []byte) error {
	if !ecdsa.VerifyASN1(&key.PublicKey, digest, sigDER(v.Sig)) {
		return errors.New("the signature does not verify over the TBS")
	}
	for name, der := range map[string][]byte{"cert": v.Cert, "cert_pad": v.CertPad, "v2_cert": v.V2Cert, "v3_fw_cert": v.V3FwCert, "v3_fw_app_cert": v.V3AppCert,
		"v3_fw_hsm_cert": v.V3FwHSMCert, "v3_fw_app_hsm_cert": v.V3AppHSMCert, "v3_fw_s_cert": v.V3FwSCert} {
		c, err := x509.ParseCertificate(der)
		if err != nil {
			return fmt.Errorf("%s: %w", name, err)
		}
		if name == "cert" {
			if err := c.CheckSignature(x509.ECDSAWithSHA256, c.RawTBSCertificate, c.Signature); err == nil {
				return errors.New("cert: verified under its own subject key, not the DeviceID key")
			}
			if !ecdsa.VerifyASN1(&key.PublicKey, digest, c.Signature) {
				return errors.New("cert: signature does not verify under the DeviceID key")
			}
		}
		var found bool
		for _, e := range c.Extensions {
			switch {
			case e.Id.Equal(oidTcbInfo):
				if e.Critical || !bytes.Equal(e.Value, tcb) {
					return fmt.Errorf("%s: DiceTcbInfo is not the element's", name)
				}
				ti, err := dice.ParseTcbInfo(e.Value)
				if err != nil {
					return fmt.Errorf("%s: %w", name, err)
				}
				want, _ := dice.RootTypeVendorInfo(dice.RootTypeHardware)
				if !bytes.Equal(ti.VendorInfo, want) {
					return fmt.Errorf("%s: vendorInfo is not the hardware root type", name)
				}
				found = true
			case e.Id.Equal(oidEvidence):
				if !e.Critical {
					return fmt.Errorf("%s: the evidence extension is not critical", name)
				}
			}
		}
		if !found {
			return fmt.Errorf("%s: no DiceTcbInfo", name)
		}
	}
	return nil
}

// --- DER, minimal lengths ---

func tlv(tag byte, parts ...[]byte) []byte {
	body := bytes.Join(parts, nil)
	l, err := derLen(len(body))
	if err != nil {
		panic(lenError{err})
	}
	return append(append([]byte{tag}, l...), body...)
}

// lenError carries derLen's error out of tlv to Derive, which returns it.
type lenError struct{ error }

// errTooLong: a DER length vecgen does not encode, past two length bytes.
var errTooLong = errors.New("DER length out of range")

// derLen is the minimal DER length of n, up to 0xFFFF.
func derLen(n int) ([]byte, error) {
	switch {
	case n < 0 || n > math.MaxUint16:
		return nil, fmt.Errorf("%w: %d", errTooLong, n)
	case n < 0x80:
		return []byte{byte(n)}, nil
	case n < 0x100:
		return []byte{0x81, byte(n)}, nil
	}
	return binary.BigEndian.AppendUint16([]byte{0x82}, uint16(n)), nil
}

func derInt(mag []byte) []byte {
	mag = bytes.TrimLeft(mag, "\x00")
	if len(mag) == 0 || mag[0]&0x80 != 0 {
		mag = append([]byte{0}, mag...)
	}
	return tlv(0x02, mag)
}

func oid(o asn1.ObjectIdentifier) []byte {
	b, _ := asn1.Marshal(o)
	return b
}

func name(cn string) []byte {
	return tlv(0x30, tlv(0x31, tlv(0x30, oid(asn1.ObjectIdentifier{2, 5, 4, 3}), tlv(0x13, []byte(cn)))))
}

var sigAlg = tlv(0x30, oid(asn1.ObjectIdentifier{1, 2, 840, 10045, 4, 3, 2}))

// tbs is the alias TBSCertificate: the serial is the nonce's first eight
// bytes, the leading one read positive and non-zero (0x40 | its low six bits).
func tbs(nonce, pub, tcb, uccs []byte) []byte {
	serial := append([]byte{0x40 | nonce[0]&0x3F}, nonce[1:8]...)
	spki := tlv(0x30,
		tlv(0x30, oid(asn1.ObjectIdentifier{1, 2, 840, 10045, 2, 1}), oid(asn1.ObjectIdentifier{1, 2, 840, 10045, 3, 1, 7})),
		tlv(0x03, []byte{0x00, 0x04}, pub))
	exts := tlv(0xA3, tlv(0x30,
		tlv(0x30, oid(oidTcbInfo), tlv(0x04, tcb)),
		tlv(0x30, oid(oidEvidence), []byte{0x01, 0x01, 0xFF}, tlv(0x04, tlv(0x30, tlv(0x04, uccs))))))
	return tlv(0x30,
		tlv(0xA0, []byte{0x02, 0x01, 0x02}),
		tlv(0x02, serial),
		sigAlg,
		name("tfw DeviceID"),
		tlv(0x30, tlv(0x17, []byte("200101000000Z")), tlv(0x18, []byte("99991231235959Z"))),
		name("tfw Alias"),
		spki,
		exts)
}

func sigDER(raw []byte) []byte {
	return tlv(0x30, derInt(raw[:32]), derInt(raw[32:]))
}

func cert(tbs, sig []byte) []byte {
	return tlv(0x30, tbs, sigAlg, tlv(0x03, []byte{0x00}, sigDER(sig)))
}

// --- the header ---

// defineSpan finds `#define NAME \` and its continuation lines.
func defineSpan(h []byte, name string) (start, end int, err error) {
	re := regexp.MustCompile(`(?m)^#define ` + name + ` \\\n((?:    "[^"\n]*" \\\n)*    "[^"\n]*"\n)`)
	loc := re.FindSubmatchIndex(h)
	if loc == nil {
		return 0, 0, fmt.Errorf("no #define %s", name)
	}
	return loc[2], loc[3], nil
}

var hexByte = regexp.MustCompile(`\\x([0-9A-F]{2})`)

func defineBytes(h []byte, name string) ([]byte, error) {
	s, e, err := defineSpan(h, name)
	if err != nil {
		return nil, err
	}
	var out []byte
	for _, m := range hexByte.FindAllSubmatch(h[s:e], -1) {
		b, _ := hex.DecodeString(string(m[1]))
		out = append(out, b...)
	}
	return out, nil
}

// replaceDefine rewrites a define's bytes, keeping its bytes per line.
func replaceDefine(h []byte, name string, val []byte) ([]byte, error) {
	s, e, err := defineSpan(h, name)
	if err != nil {
		return nil, err
	}
	first := h[s : bytes.IndexByte(h[s:], '\n')+s]
	per := len(hexByte.FindAll(first, -1))
	var b strings.Builder
	for i := 0; i < len(val); i += per {
		j := min(i+per, len(val))
		b.WriteString(`    "`)
		for _, c := range val[i:j] {
			fmt.Fprintf(&b, `\x%02X`, c)
		}
		b.WriteString(`"`)
		if j < len(val) {
			b.WriteString(` \`)
		}
		b.WriteString("\n")
	}
	return append(append(bytes.Clone(h[:s]), b.String()...), h[e:]...), nil
}

func replaceLen(h []byte, name string, n int) ([]byte, error) {
	re := regexp.MustCompile(`(?m)^(#define ` + name + ` )\d+u$`)
	if !re.Match(h) {
		return nil, fmt.Errorf("no #define %s", name)
	}
	return re.ReplaceAll(h, []byte("${1}"+strconv.Itoa(n)+"u")), nil
}

// SpliceHeader writes the derived vectors into the header.
func SpliceHeader(h []byte, v *Vectors) ([]byte, error) {
	var err error
	for _, d := range []struct {
		name string
		val  []byte
		len  bool
	}{
		{"TFWV_ALIAS_CERT_SIG", v.Sig, false},
		{"TFWV_ALIAS_TBS_DIGEST", v.TBSDigest, false},
		{"TFWV_ALIAS_CERT", v.Cert, true},
		{"TFWV_ALIAS_CERT_PAD", v.CertPad, true},
		{"TFWV_ALIAS_CERT_BAD_OUTER", v.BadOuter, true},
		{"TFWV_ALIAS_CERT_BAD_INNER", v.BadInner, true},
		{"TFWV_ALIAS_V2_TBS_DIGEST", v.V2TBSDigest, false},
		{"TFWV_ALIAS_V2_CERT", v.V2Cert, true},
		{"TFWV_ALIAS_V3_FW_TBS_DIGEST", v.V3FwTBSDigest, false},
		{"TFWV_ALIAS_V3_FW_CERT", v.V3FwCert, true},
		{"TFWV_ALIAS_V3_FW_APP_TBS_DIGEST", v.V3AppTBSDigest, false},
		{"TFWV_ALIAS_V3_FW_APP_CERT", v.V3AppCert, true},
		{"TFWV_ALIAS_V3_FW_HSM_TBS_DIGEST", v.V3FwHSMTBSDigest, false},
		{"TFWV_ALIAS_V3_FW_HSM_CERT", v.V3FwHSMCert, true},
		{"TFWV_ALIAS_V3_FW_APP_HSM_TBS_DIGEST", v.V3AppHSMTBSDigest, false},
		{"TFWV_ALIAS_V3_FW_APP_HSM_CERT", v.V3AppHSMCert, true},
		{"TFWV_ALIAS_V3_FW_S_TBS_DIGEST", v.V3FwSTBSDigest, false},
		{"TFWV_ALIAS_V3_FW_S_CERT", v.V3FwSCert, true},
	} {
		if h, err = replaceDefine(h, d.name, d.val); err != nil {
			return nil, err
		}
		if d.len {
			if h, err = replaceLen(h, d.name+"_LEN", len(d.val)); err != nil {
				return nil, err
			}
		}
	}
	return h, nil
}

// mirrorRe is vecAliasCertHex's block in vectors_test.go: `= "" +` and one
// 32-byte line of hex per line after it, each indented two tabs.
var mirrorRe = regexp.MustCompile(`(vecAliasCertHex = "" \+\n)((?:\t\t"[0-9a-f]*"(?: \+)?\n)+)`)

// SpliceMirror writes the certificate into vecAliasCertHex.
func SpliceMirror(m []byte, v *Vectors) ([]byte, error) {
	loc := mirrorRe.FindSubmatchIndex(m)
	if loc == nil {
		return nil, errors.New("no vecAliasCertHex")
	}
	h := hex.EncodeToString(v.Cert)
	var b strings.Builder
	for i := 0; i < len(h); i += 64 {
		j := min(i+64, len(h))
		b.WriteString("\t\t\"" + h[i:j] + "\"")
		if j < len(h) {
			b.WriteString(" +")
		}
		b.WriteString("\n")
	}
	return append(append(bytes.Clone(m[:loc[4]]), b.String()...), m[loc[5]:]...), nil
}
