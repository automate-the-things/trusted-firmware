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
// running application supplied through tfw_app_evidence. Where none did, a
// version-1 or version-2 claims set carries the firmware's own measurement, and
// the "app" layer of a version-3 one is 32 zero bytes, returned without an
// error: they match no reference.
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
// carries. Without oemid (258) and hwmodel (259) the set is accepted only if
// it is exactly what src/caps/uccs.c (version 1) or src/caps/uccs_v2.c
// (version 2) writes: keys in ascending order; eat_nonce (10) and ueid (256)
// (tfw_uccs_nonce_ueid); eat_profile (265) and submods (266) both, version 2,
// or neither, version 1; and measurements (273) (tfw_uccs_measurements), one
// CoSWID that is exactly coswid() in uccs.c: tag-id (0) its TAG_ID,
// software-name (1) "tfw", entity (2) {entity-name (31) "tfw", role (33)
// tag-creator}, evidence (3) one file "app" and its SHA-256 hash, and
// tag-version (12) 0. Anything else, a tag that does not decode, payload (6),
// version 3's software-version (13) or its layers, is an *EvidenceError;
// ApplicationEvidence and SecurityEventDigest both read it.
func (c uccsClaims) legacyApp() ([ApplicationEvidenceLen]byte, error) {
	var out [ApplicationEvidenceLen]byte
	if err := c.legacyClaims(); err != nil {
		return out, err
	}
	coswid, err := c.measurementTag()
	if err != nil {
		return out, err
	}
	evidence, ok := coswid[coEvidence].(map[uint64]any)
	if !ok {
		return out, evidenceErr("CoSWID has no evidence map (3)")
	}
	if err := legacyIdentity(coswid); err != nil {
		return out, err
	}
	file, ok := evidence[coFile].(map[uint64]any)
	if !ok || len(evidence) != 1 {
		return out, evidenceErr("evidence is not exactly one file (17)")
	}
	if name, ok := file[24].(string); !ok || name != layerApp || len(file) != 2 {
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

// legacyClaims checks the claims of a set without oemid (258) and hwmodel
// (259) against the two maps the device writes: {10, 256, 273} (uccs.c
// tfw_uccs_encode) and {10, 256, 265, 266, 273} (uccs_v2.c
// tfw_uccs_encode_v2). readClaims has checked the eat_profile value and the
// submods shape; here the "a6" digest is taken only beside the version-2
// eat_profile.
func (c uccsClaims) legacyClaims() error {
	if c.unordered {
		return evidenceErr("claims set: map keys are not in ascending order (RFC 8949 §4.2.1)")
	}
	if err := onlyKeys("claims set", c.claims, claimNonce, claimUEID, claimEATProfile, claimMeasurements); err != nil {
		return err
	}
	if n, ok := c.claims[claimNonce].([]byte); !ok || len(n) != nonceLen {
		return evidenceErr("eat_nonce (10) is not a byte string of exactly 32 bytes")
	}
	if u, ok := c.claims[claimUEID].([]byte); !ok || len(u) != ueidLen || u[0] != ueidTypeRAND {
		return evidenceErr("ueid (256) is not 17 bytes beginning with the RAND type byte 0x01")
	}
	_, profile := c.claims[claimEATProfile]
	if c.a6 != nil && !profile {
		return evidenceErr(`submods (266) "a6" without eat_profile (265): only version 2 writes a6, beside its profile`)
	}
	if profile && c.a6 == nil {
		return evidenceErr("eat_profile (265) without submods (266): version 2 writes both")
	}
	return nil
}

// legacyIdentity checks the CoSWID's items other than evidence against
// coswid() in src/caps/uccs.c, key by key and value by value: the tag is the
// same in every version-1 and version-2 image.
func legacyIdentity(coswid map[uint64]any) error {
	if _, ok := coswid[coPayload]; ok {
		return evidenceErr("CoSWID payload (6) on the evidence tag: the device reports evidence (3) only")
	}
	if _, ok := coswid[coSoftwareVersion]; ok {
		return evidenceErr("CoSWID software-version (13) in a set without oemid (258) and hwmodel (259): only version 3 writes it")
	}
	if id, ok := coswid[coTagID].([]byte); !ok || !bytes.Equal(id, legacyTagID[:]) {
		return evidenceErr("CoSWID tag-id (0) is not the version-1/2 tag id bcc71007-1a66-53c1-967e-f0d3d5ede421")
	}
	if name, ok := coswid[coSoftwareName].(string); !ok || name != coswidName {
		return evidenceErr(`CoSWID software-name (1) is not "tfw"`)
	}
	entity, ok := coswid[coEntity].(map[uint64]any)
	if !ok {
		return evidenceErr("CoSWID entity (2) is not an entity map")
	}
	if name, ok := entity[coEntityName].(string); !ok || name != coswidName {
		return evidenceErr(`CoSWID entity (2) entity-name (31) is not "tfw"`)
	}
	if role, ok := entity[coRole].(uint64); !ok || role != roleTagCreator {
		return evidenceErr("CoSWID entity (2) role (33) is not tag-creator (1)")
	}
	if err := onlyKeys("CoSWID entity (2)", entity, coEntityName, coRole); err != nil {
		return err
	}
	if v, ok := coswid[coTagVersion].(uint64); !ok || v != coswidTagVersion {
		return evidenceErr("CoSWID tag-version (12) is not 0")
	}
	return onlyKeys("CoSWID", coswid, coTagID, coSoftwareName, coEntity, coEvidence, coTagVersion)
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
// and hwmodel (259) is read as version 1 or 2 and accepted only if it is
// exactly what src/caps/uccs.c or src/caps/uccs_v2.c writes (see
// legacyApp): eat_nonce (10) and ueid (256) always, and "a6" only beside the
// version-2 eat_profile (265), never alone. A version-3 set that lost its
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
		// accepted only as uccs.c or uccs_v2.c writes it: a version-3 set
		// that lost its root, a tag that does not decode, or an "a6"
		// without the version-2 eat_profile is refused.
		reason := err.Error()
		if ee := (*EvidenceError)(nil); errors.As(err, &ee) {
			reason = ee.Reason
		}
		return nil, false, evidenceErr("without oemid (258) and hwmodel (259) the set is version 1 or 2, and is not what the device writes: " + reason)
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

// legacyTagID is the version-1/2 CoSWID's tag-id (0), TAG_ID in
// src/caps/uccs.c: uuid5(NAMESPACE_URL,
// "https://github.com/jeremyhahn/trusted-firmware/coswid/firmware").
var legacyTagID = [16]byte{
	0xBC, 0xC7, 0x10, 0x07, 0x1A, 0x66, 0x53, 0xC1,
	0x96, 0x7E, 0xF0, 0xD3, 0xD5, 0xED, 0xE4, 0x21,
}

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

// uccsClaimsMax is the longest claims set the firmware writes: the length is
// a uint16_t on the wire (tfw_uccs_v3_len and the 16-bit writer
// tfw_writer16_t, src/caps/uccs_v3.h; versions 1 and 2 go through the 8-bit
// tfw_writer_t and are shorter still).
const uccsClaimsMax = 0xFFFF

// readClaims decodes a version-1, version-2 or version-3 claims set. The generic decoder
// takes no text-keyed map and no negative integer, which only submods holds,
// so the top-level map is walked here and submods read by its one shape.
// A set longer than uccsClaimsMax is refused before any of it is read.
func readClaims(uccs []byte) (uccsClaims, error) {
	var c uccsClaims
	if len(uccs) > uccsClaimsMax {
		return c, evidenceErr(fmt.Sprintf("claims set: %d bytes, longer than the %d the device writes", len(uccs), uccsClaimsMax))
	}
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
