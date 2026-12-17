// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package tfw

import (
	"bytes"
	"crypto/x509"
	"encoding/asn1"
	"errors"
	"fmt"
)

// ApplicationEvidenceLen is the width of the value in the measurements claim
// (273): one sha-256 hash-entry, 32 opaque bytes. The key, the width and the
// meaning are go-xkms's dice-device-identity row; this module only reads them.
const ApplicationEvidenceLen = 32

// oidUCCSEvidence is tcg-dice-UCCS-evidence, TCG DICE Attestation
// Architecture r23: the alias certificate's one extension.
var oidUCCSEvidence = asn1.ObjectIdentifier{2, 23, 133, 5, 4, 6}

// EvidenceError reports a certificate or claims set that is not the shape the
// device writes (docs/dice-attestation/api.md). It matches ErrBadFormat.
type EvidenceError struct {
	Reason string
}

// Error implements error. The text is for a log line: match with errors.As.
func (e *EvidenceError) Error() string { return "tfw: malformed evidence: " + e.Reason }

// Is reports whether target is ErrBadFormat, the category an EvidenceError belongs to.
func (e *EvidenceError) Is(target error) bool { return target == ErrBadFormat }

func evidenceErr(reason string) error { return &EvidenceError{Reason: reason} }

// AliasUCCS returns the claims set the alias certificate der carries in its
// tcg-dice-UCCS-evidence extension (UccsEvidence ::= SEQUENCE { uccs OCTET
// STRING }). It checks the shape only: the certificate's signature, and so
// whether the claims are the device's, is go-xkms's to verify.
func AliasUCCS(der []byte) ([]byte, error) {
	cert, err := x509.ParseCertificate(der)
	if err != nil {
		return nil, errors.Join(evidenceErr("not a certificate"), err)
	}
	for _, ext := range cert.Extensions {
		if !ext.Id.Equal(oidUCCSEvidence) {
			continue
		}
		var ev struct{ UCCS []byte }
		rest, err := asn1.Unmarshal(ext.Value, &ev)
		if err != nil {
			return nil, errors.Join(evidenceErr("tcg-dice-UCCS-evidence is not a UccsEvidence"), err)
		}
		if len(rest) != 0 {
			return nil, evidenceErr("trailing bytes after the UccsEvidence")
		}
		return ev.UCCS, nil
	}
	return nil, evidenceErr("no tcg-dice-UCCS-evidence extension")
}

// ApplicationEvidence returns the 32 bytes in the measurements claim (273) of
// the claims set uccs: the value of the one sha-256 hash-entry of the one file,
// "app", in the evidence CoSWID of the one [258, CoSWID] entry. The claims set
// is version 1 or version 2 (eat_profile 265 and submods 266 beside 273, see
// SecurityEventDigest); either answers the same 32 bytes. A version-3 claims
// set (oemid 258 or hwmodel 259 present) answers its "app" layer, as DeviceLayers reads it,
// and one without an "app" layer is an *EvidenceError: version 3 never puts
// the firmware's hash in the application's place.
//
// The bytes are opaque. Which bytes they are is the device's choice: those a
// running application supplied through tfw_app_evidence, or, where none did,
// the firmware's own measurement, so that 273 is never absent and never zeros.
// What they mean is decided by matching them against a registered reference,
// which is go-xkms's. Any other width, and any other shape, is an
// *EvidenceError: there is no shorter or longer evidence to fall back on.
func ApplicationEvidence(uccs []byte) ([ApplicationEvidenceLen]byte, error) {
	c, err := readClaims(uccs)
	if err != nil {
		return [ApplicationEvidenceLen]byte{}, err
	}
	if c.v3() {
		return c.appLayer()
	}
	return c.legacyApp()
}

// legacyApp reads the measurement a version-1 or version-2 claims set
// carries, the one the device writes (tfw_uccs_measurements in
// src/caps/uccs.c, called by both versions): exactly one CoSWID whose
// evidence is one file "app" and its SHA-256 hash. Anything else, a tag that
// does not decode, a map without evidence or version 3's layers, is an
// *EvidenceError; ApplicationEvidence and SecurityEventDigest both read it.
func (c uccsClaims) legacyApp() ([ApplicationEvidenceLen]byte, error) {
	var out [ApplicationEvidenceLen]byte
	meas, ok := c.claims[claimMeasurements]
	if !ok {
		return out, evidenceErr("no measurements claim (273)")
	}
	entries, ok := meas.([]any)
	if !ok || len(entries) != 1 {
		return out, evidenceErr("measurements claim is not exactly one entry")
	}
	pair, ok := entries[0].([]any)
	if !ok || len(pair) != 2 {
		return out, evidenceErr("measurement is not a [content-type, content] pair")
	}
	if ct, ok := pair[0].(uint64); !ok || ct != 258 {
		return out, evidenceErr("measurement content type is not 258, application/swid+cbor")
	}
	tag, ok := pair[1].([]byte)
	if !ok {
		return out, evidenceErr("measurement content is not a byte string")
	}
	v, err := cborDecode(tag)
	if err != nil {
		return out, evidenceErr("CoSWID: " + err.Error())
	}
	coswid, ok := v.(map[uint64]any)
	if !ok {
		return out, evidenceErr("CoSWID is not a map")
	}
	evidence, ok := coswid[3].(map[uint64]any)
	if !ok {
		return out, evidenceErr("CoSWID has no evidence map (3)")
	}
	file, ok := evidence[17].(map[uint64]any)
	if !ok || len(evidence) != 1 {
		return out, evidenceErr("evidence is not exactly one file (17)")
	}
	if name, ok := file[24].(string); !ok || name != "app" || len(file) != 2 {
		return out, evidenceErr(`file is not exactly fs-name (24) "app" and a hash (7)`)
	}
	hash, ok := file[7].([]any)
	if !ok || len(hash) != 2 {
		return out, evidenceErr("file hash is not a [hash-alg-id, hash-value] entry")
	}
	if alg, ok := hash[0].(uint64); !ok || alg != 1 {
		return out, evidenceErr("file hash-alg-id is not 1, sha-256")
	}
	value, ok := hash[1].([]byte)
	if !ok || len(value) != ApplicationEvidenceLen {
		return out, evidenceErr("file hash-value is not 32 bytes")
	}
	copy(out[:], value)
	return out, nil
}

// SecurityEventDigest returns the "a6" entry of the submods claim (266) of
// the claims set uccs exactly as the device wrote it: the Detached Submodule
// Digest [-16, SHA-256 digest] of the security-event record, 36 bytes
// (82 2F 58 20 and the digest; TFW_HSM_DSD_LEN in src/core/hsm_digest.h).
//
// A version-1 claims set has no submods: the answer is nil, false and no
// error. A claims set whose submods or eat_profile (265) is present but not
// what the device writes (src/caps/uccs_v2.c) is an *EvidenceError, as is one
// ApplicationEvidence refuses: the claims set is read whole. A version-3
// claims set is read as DeviceLayers reads it, and refused as it refuses, so
// a malformed layer set never reports a digest or its absence; a valid one
// without an "app" layer answers as any other. A set without oemid (258)
// and hwmodel (259) is read as version 1 or 2: its one measurement must be
// the "app" file ApplicationEvidence reads. A version-3 set that lost its
// root (a file array, or one file not named "app"), or a measurement whose
// tag does not decode or holds no evidence, is refused, a6 or not, never
// answered as version 1 or 2. Whether the digest matches a record is go-xkms's to decide.
func SecurityEventDigest(uccs []byte) ([]byte, bool, error) {
	c, err := readClaims(uccs)
	if err != nil {
		return nil, false, err
	}
	if c.v3() {
		// The digest belongs to the set it came with: a malformed
		// version-3 layer set is refused, HSM or not, and a valid one need
		// not carry "app".
		if _, err := c.deviceLayers(); err != nil {
			return nil, false, err
		}
	} else if _, err := c.legacyApp(); err != nil {
		// Without oemid (258) and hwmodel (259) the set is version 1 or 2,
		// whose one measurement is the "app" file: a version-3 set that lost
		// its root, or a tag that does not decode, is refused.
		reason := err.Error()
		if ee := (*EvidenceError)(nil); errors.As(err, &ee) {
			reason = ee.Reason
		}
		return nil, false, evidenceErr("without oemid (258) and hwmodel (259) the set is version 1 or 2, and its measurement is not: " + reason)
	}
	if c.a6 == nil {
		return nil, false, nil
	}
	return c.a6, true, nil
}

// Claim keys and values of the version-2 claims set (src/caps/uccs_v2.c).
const (
	claimEATProfile   = 265
	claimSubmods      = 266
	claimMeasurements = 273
	uccsProfileV2     = "https://github.com/jeremyhahn/trusted-firmware/uccs/2"
	submodSecurity    = "a6"
	// dsdLen is the "a6" entry's width: 82 2F 58 20 and 32 digest bytes.
	dsdLen = 36
)

// uccsClaims is a decoded claims set: every claim but submods as cborDecode
// reads it, and the submods "a6" entry as raw bytes, nil when there is no
// submods claim.
type uccsClaims struct {
	claims map[uint64]any
	a6     []byte
	// unordered reports a map, the claims set's or one inside it, whose
	// keys are out of ascending order; the version-3 path refuses it.
	unordered bool
}

// readClaims decodes a version-1, version-2 or version-3 claims set. The generic decoder
// takes no text-keyed map and no negative integer, which only submods holds,
// so the top-level map is walked here and submods read by its one shape.
func readClaims(uccs []byte) (uccsClaims, error) {
	var c uccsClaims
	r := cborReader{b: uccs}
	major, arg, err := r.head()
	if err == nil && major != 5 {
		// Not a map: report a decode error first, as a whole decode would.
		if _, derr := cborDecode(uccs); derr != nil {
			return c, evidenceErr("claims set: " + derr.Error())
		}
		return c, evidenceErr("claims set is not a map")
	}
	var n int
	if err == nil {
		n, err = r.count(arg)
	}
	if err != nil {
		return c, evidenceErr("claims set: " + err.Error())
	}
	c.claims = make(map[uint64]any, n)
	submods := false
	var prev uint64
	for i := range n {
		k, err := r.item(1)
		if err != nil {
			return c, evidenceErr("claims set: " + err.Error())
		}
		key, ok := k.(uint64)
		if !ok {
			return c, evidenceErr(fmt.Sprintf("claims set: map key %v is not an unsigned integer", k))
		}
		if _, dup := c.claims[key]; dup || (key == claimSubmods && submods) {
			return c, evidenceErr(fmt.Sprintf("claims set: map key %d appears twice", key))
		}
		r.keyOrder(i, key, &prev)
		if key == claimSubmods {
			submods = true
			if c.a6, err = r.submods(); err != nil {
				return c, evidenceErr("submods (266): " + err.Error())
			}
			continue
		}
		v, err := r.item(1)
		if err != nil {
			return c, evidenceErr("claims set: " + err.Error())
		}
		c.claims[key] = v
	}
	if len(r.b) != 0 {
		return c, evidenceErr(fmt.Sprintf("claims set: %d trailing bytes after the item", len(r.b)))
	}
	c.unordered = r.unordered
	if p, ok := c.claims[claimEATProfile]; ok {
		if s, ok := p.(string); !ok || s != uccsProfileV2 {
			return c, evidenceErr("eat_profile (265) is not " + uccsProfileV2)
		}
	}
	return c, nil
}

// submods reads the submods claim's value: a map holding exactly the one
// entry the device writes, "a6", a Detached Submodule Digest. It returns a
// copy of that entry's bytes.
func (r *cborReader) submods() ([]byte, error) {
	major, arg, err := r.head()
	if err != nil {
		return nil, err
	}
	if major != 5 {
		return nil, errors.New("not a map")
	}
	if arg != 1 {
		return nil, fmt.Errorf("%d entries, not exactly %q", arg, submodSecurity)
	}
	k, err := r.item(2)
	if err != nil {
		return nil, err
	}
	if name, ok := k.(string); !ok || name != submodSecurity {
		return nil, fmt.Errorf("key %v is not %q", k, submodSecurity)
	}
	// [-16, bstr .size 32]: 82, then 2F (major 1, argument 15), then 58 20.
	if len(r.b) < dsdLen || !bytes.Equal(r.b[:4], []byte{0x82, 0x2F, 0x58, 0x20}) {
		return nil, fmt.Errorf("%q is not a [-16, 32-byte SHA-256 digest] Detached Submodule Digest", submodSecurity)
	}
	a6 := bytes.Clone(r.b[:dsdLen])
	r.b = r.b[dsdLen:]
	return a6, nil
}
