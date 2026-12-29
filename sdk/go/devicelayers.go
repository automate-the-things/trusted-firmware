// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package tfw

import (
	"bytes"
	"fmt"
	"slices"
)

// Claim keys of the version-3 claims set (src/caps/uccs_v3.c,
// docs/manifest-device-layers/adr-claims-layout.md decisions 2 and 3).
const (
	claimOEMID   = 258 // oemid, RFC 9711 section 4.2.3: a PEN, unsigned
	claimHWModel = 259 // hwmodel, RFC 9711 section 4.2.4: a byte string
	claimNonce   = 10  // eat_nonce, RFC 9711 section 4.1: 32 bytes
	claimUEID    = 256 // ueid, RFC 9711 section 4.2.1: type byte and 16
	// nonceLen is the eat_nonce the device writes: the 32-byte challenge.
	nonceLen = 32
	// ueidLen is the ueid the device writes: the type byte and 16 random
	// bytes.
	ueidLen = 17
	// ueidTypeRAND is RFC 9711's type byte of a random UEID (section 4.2.1).
	ueidTypeRAND = 0x01
	// oemidPEN is the only oemid a version-3 claims set carries: the
	// project's Private Enterprise Number, a CBOR unsigned integer (ADR
	// decision 3).
	oemidPEN = 29377
	// hwmodelLen is the length of every hwmodel the device writes: go-xkms's
	// EAT profile (section 3) names it as 3 bytes, the board number
	// (big-endian, 0 reserved) then the crypto tier.
	hwmodelLen = 3
	// layerFW is the firmware's layer, present in every version-3 set.
	layerFW = "fw"
	// layerApp is the application's layer: the application's hash only,
	// never the firmware's (ADR decision 2).
	layerApp = "app"
)

// CoSWID item keys of the evidence tag (RFC 9393 section 6.1, src/caps/uccs_v3.c).
const (
	coTagID           = 0
	coSoftwareName    = 1
	coEntity          = 2
	coEvidence        = 3
	coPayload         = 6
	coTagVersion      = 12
	coSoftwareVersion = 13
	coEntityName      = 31
	coRole            = 33
	coFile            = 17
	// roleTagCreator is RFC 9393's tag-creator role (section 4.2).
	roleTagCreator = 1
	// tagIDLen is the tag-id's length: a 16-byte UUID (ADR decision 2).
	tagIDLen = 16
	// coswidName is the software-name (1) and entity-name (31) of every
	// CoSWID the device writes: SW_NAME and ENT_NAME in src/caps/uccs.c,
	// SW_NAME in src/caps/uccs_v3.c.
	coswidName = "tfw"
	// coswidTagVersion is the tag-version (12) of every CoSWID the device
	// writes, versions 1 to 3.
	coswidTagVersion = 0
	// softwareVersionMax is the longest software-version (13) uccs_v3.c
	// writes: its length is one byte.
	softwareVersionMax = 255
)

// Layer is one measured layer of the device: its fs-name in the evidence
// CoSWID ("fw", "app", and later "boot", "s", "m7", "ta") and the sha-256
// hash-value the device wrote for it. A layer whose measurement was missing
// at run time is 32 zero bytes, which never matches a reference digest.
type Layer struct {
	Name        string
	Measurement [ApplicationEvidenceLen]byte
}

// DeviceLayerSet is what a version-3 claims set says about the device: each
// measured layer, in the order the device wrote them, and the hardware root's
// oemid (258) and hwmodel (259). Which root and tier that model is, and
// whether each measurement matches the image's reference CoSWID, is go-xkms's
// to appraise.
type DeviceLayerSet struct {
	Layers  []Layer
	OEMID   uint64
	HWModel []byte
}

// DeviceLayers decodes the version-3 claims set uccs
// (docs/manifest-device-layers/adr-claims-layout.md): oemid (258), hwmodel
// (259), and the measurements claim (273), one [258, CoSWID] whose evidence
// file (17) holds one file-entry per layer, bare for one layer and an array of
// two or more otherwise, each exactly {hash (7): [1, h32], fs-name (24)}.
//
// The set must be complete and as the device writes it: every map's keys in
// ascending order (core-deterministic CBOR), the CoSWID's included; no
// eat_profile (265), which only version 2 writes; eat_nonce (10) 32 bytes
// (whether it is the caller's challenge is the verifier's to check); ueid
// (256) 17 bytes, the first the RAND type 0x01; oemid is PEN 29377, hwmodel
// is exactly 3 bytes whose board number (the first two) is not 0,
// the CoSWID carries tag-id, tag-version, software-name, entity and
// software-version, and the layers include "fw". The set is closed: a claim,
// CoSWID, entity, evidence or file-entry item the device does not write is
// refused, payload (6) on the evidence tag among them (the table is
// docs/plans/1555.md, slice 4). An incomplete set is an *EvidenceError, never
// a partial result.
//
// A version-1 or version-2 claims set (neither oemid nor hwmodel) is refused: its one file,
// "app", is the application's hash or, without one, the firmware's, so it
// names no layer (the ADR withdraws that convention); read it with
// ApplicationEvidence. Any other shape is an *EvidenceError.
func DeviceLayers(uccs []byte) (DeviceLayerSet, error) {
	var out DeviceLayerSet
	c, err := readClaims(uccs)
	if err != nil {
		return out, err
	}
	return c.deviceLayers()
}

// v3 reports whether the claims set is version 3: either root claim, oemid
// (258) or hwmodel (259), present. Versions 1 and 2 carry neither, so a set
// with only one of them is an incomplete version-3 set, never a legacy one.
func (c uccsClaims) v3() bool {
	_, oemid := c.claims[claimOEMID]
	_, hwmodel := c.claims[claimHWModel]
	return oemid || hwmodel
}

// deviceLayers reads the root and the layers of a decoded version-3 claims
// set.
func (c uccsClaims) deviceLayers() (DeviceLayerSet, error) {
	if !c.v3() {
		return DeviceLayerSet{}, evidenceErr("no oemid (258): a version-1 or version-2 claims set names no layers")
	}
	if c.unordered {
		return DeviceLayerSet{}, evidenceErr("claims set: map keys are not in ascending order (RFC 8949 §4.2.1)")
	}
	if _, ok := c.claims[claimEATProfile]; ok {
		// Version 3 omits eat_profile until it has its own profile
		// identifier (ADR decision 1); the one readClaims accepts is v2's.
		return DeviceLayerSet{}, evidenceErr("eat_profile (265) on a version-3 set: the profile it names is version 2's")
	}
	// The set carries what the device writes and nothing else; submods
	// (266), the one optional claim, readClaims has read already.
	if err := onlyKeys("claims set", c.claims, claimNonce, claimUEID, claimOEMID, claimHWModel, claimMeasurements); err != nil {
		return DeviceLayerSet{}, err
	}
	// Whether the nonce is the caller's challenge is the verifier's to check;
	// here only that the set carries one, and the device's identifier.
	if n, ok := c.claims[claimNonce].([]byte); !ok || len(n) != nonceLen {
		return DeviceLayerSet{}, evidenceErr("eat_nonce (10) is not a byte string of exactly 32 bytes")
	}
	if u, ok := c.claims[claimUEID].([]byte); !ok || len(u) != ueidLen || u[0] != ueidTypeRAND {
		return DeviceLayerSet{}, evidenceErr("ueid (256) is not 17 bytes beginning with the RAND type byte 0x01")
	}
	o, ok := c.claims[claimOEMID]
	if !ok {
		return DeviceLayerSet{}, evidenceErr("no oemid (258) beside hwmodel (259): a version-3 set names its OEM")
	}
	oemid, ok := o.(uint64)
	if !ok {
		return DeviceLayerSet{}, evidenceErr("oemid (258) is not an unsigned integer")
	}
	if oemid != oemidPEN {
		return DeviceLayerSet{}, evidenceErr(fmt.Sprintf("oemid (258) is %d, not PEN %d", oemid, oemidPEN))
	}
	hw, ok := c.claims[claimHWModel].([]byte)
	if !ok || len(hw) != hwmodelLen {
		return DeviceLayerSet{}, evidenceErr("hwmodel (259) is not a byte string of exactly 3 bytes")
	}
	if hw[0] == 0 && hw[1] == 0 {
		return DeviceLayerSet{}, evidenceErr("hwmodel (259) names board number 0, which go-xkms reserves")
	}
	coswid, err := c.measurementTag()
	if err != nil {
		return DeviceLayerSet{}, err
	}
	if err := coswidIdentity(coswid); err != nil {
		return DeviceLayerSet{}, err
	}
	evidence, ok := coswid[coEvidence].(map[uint64]any)
	if !ok {
		return DeviceLayerSet{}, evidenceErr("CoSWID has no evidence map (3)")
	}
	files, ok := evidence[coFile]
	if !ok || len(evidence) != 1 {
		return DeviceLayerSet{}, evidenceErr("evidence is not exactly a file item (17)")
	}
	var entries []any
	switch f := files.(type) {
	case map[uint64]any:
		entries = []any{f}
	case []any:
		if len(f) < 2 {
			return DeviceLayerSet{}, evidenceErr("file (17) is an array of fewer than two entries (RFC 9393 one-or-more)")
		}
		entries = f
	default:
		return DeviceLayerSet{}, evidenceErr("file (17) is neither a file-entry nor an array of them")
	}
	layers := make([]Layer, 0, len(entries))
	seen := make(map[string]struct{}, len(entries))
	for i, e := range entries {
		l, err := fileLayer(i, e)
		if err != nil {
			return DeviceLayerSet{}, err
		}
		if _, dup := seen[l.Name]; dup {
			return DeviceLayerSet{}, evidenceErr(fmt.Sprintf("layer %q appears twice", l.Name))
		}
		seen[l.Name] = struct{}{}
		layers = append(layers, l)
	}
	if _, ok := seen[layerFW]; !ok {
		return DeviceLayerSet{}, evidenceErr(`no "fw" layer: every version-3 set measures the firmware`)
	}
	return DeviceLayerSet{Layers: layers, OEMID: oemid, HWModel: bytes.Clone(hw)}, nil
}

// coswidIdentity checks the evidence CoSWID's identity items, each exactly
// what src/caps/uccs_v3.c writes (ADR decision 2, RFC 9393): tag-id (0) a
// 16-byte UUID, the image's own; software-name (1) "tfw"; entity (2)
// {entity-name (31) "tfw", role (33) tag-creator}; tag-version (12) 0; and
// software-version (13) text of 1 to 255 bytes. The name and tag-version are
// the constants legacyIdentity holds versions 1 and 2 to.
func coswidIdentity(coswid map[uint64]any) error {
	if id, ok := coswid[coTagID].([]byte); !ok || len(id) != tagIDLen {
		return evidenceErr("CoSWID tag-id (0) is not a 16-byte UUID")
	}
	if v, ok := coswid[coTagVersion].(uint64); !ok || v != coswidTagVersion {
		return evidenceErr("CoSWID tag-version (12) is not 0")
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
	if v, ok := coswid[coSoftwareVersion].(string); !ok || v == "" || len(v) > softwareVersionMax {
		return evidenceErr("CoSWID software-version (13) is not text of 1 to 255 bytes")
	}
	if err := onlyKeys("CoSWID entity (2)", entity, coEntityName, coRole); err != nil {
		return err
	}
	if _, ok := coswid[coPayload]; ok {
		// An evidence tag reports what the device measured; a payload is
		// what a reference tag says it should be (RFC 9393 section 2.9.2).
		return evidenceErr("CoSWID payload (6) on the evidence tag: the device reports evidence (3) only")
	}
	return onlyKeys("CoSWID", coswid, coTagID, coSoftwareName, coEntity, coEvidence, coTagVersion, coSoftwareVersion)
}

// onlyKeys refuses a map with a key outside allowed, naming the smallest such
// key so the error does not depend on map order.
func onlyKeys(what string, m map[uint64]any, allowed ...uint64) error {
	var extra []uint64
	for k := range m {
		if !slices.Contains(allowed, k) {
			extra = append(extra, k)
		}
	}
	if len(extra) == 0 {
		return nil
	}
	return evidenceErr(fmt.Sprintf("%s: item %d is not one the device writes", what, slices.Min(extra)))
}

// measurementTag returns the evidence CoSWID of the measurements claim (273):
// exactly one [258, bstr .cbor concise-swid-tag] entry.
func (c uccsClaims) measurementTag() (map[uint64]any, error) {
	meas, ok := c.claims[claimMeasurements]
	if !ok {
		return nil, evidenceErr("no measurements claim (273)")
	}
	entries, ok := meas.([]any)
	if !ok || len(entries) != 1 {
		return nil, evidenceErr("measurements claim is not exactly one entry")
	}
	pair, ok := entries[0].([]any)
	if !ok || len(pair) != 2 {
		return nil, evidenceErr("measurement is not a [content-type, content] pair")
	}
	if ct, ok := pair[0].(uint64); !ok || ct != 258 {
		return nil, evidenceErr("measurement content type is not 258, application/swid+cbor")
	}
	tag, ok := pair[1].([]byte)
	if !ok {
		return nil, evidenceErr("measurement content is not a byte string")
	}
	v, err := cborDecodeOrdered(tag)
	if err != nil {
		return nil, evidenceErr("CoSWID: " + err.Error())
	}
	coswid, ok := v.(map[uint64]any)
	if !ok {
		return nil, evidenceErr("CoSWID is not a map")
	}
	return coswid, nil
}

// layerNames is every layer fs-name the ADR fixes (decision 2,
// docs/manifest-device-layers/adr-claims-layout.md): the boot stage, the
// firmware, the application, the TrustZone secure side, the i.MX 95
// co-processor and the OP-TEE TA. Any other fs-name is refused.
var layerNames = []string{"boot", layerFW, layerApp, "s", "m7", "ta"}

// fileLayer reads file-entry i: exactly a non-empty fs-name (24), one of
// layerNames, and a sha-256 hash (7), [1, 32 bytes].
func fileLayer(i int, e any) (Layer, error) {
	var l Layer
	bad := func(why string) (Layer, error) {
		return Layer{}, evidenceErr(fmt.Sprintf("file %d: %s", i, why))
	}
	file, ok := e.(map[uint64]any)
	if !ok {
		return bad("not a file-entry map")
	}
	name, ok := file[24].(string)
	if !ok || name == "" || len(file) != 2 {
		return bad("not exactly a non-empty fs-name (24) and a hash (7)")
	}
	if !slices.Contains(layerNames, name) {
		return bad(fmt.Sprintf("fs-name (24) %q is not a layer the ADR names", name))
	}
	hash, ok := file[7].([]any)
	if !ok || len(hash) != 2 {
		return bad("hash is not a [hash-alg-id, hash-value] entry")
	}
	if alg, ok := hash[0].(uint64); !ok || alg != 1 {
		return bad("hash-alg-id is not 1, sha-256")
	}
	value, ok := hash[1].([]byte)
	if !ok || len(value) != ApplicationEvidenceLen {
		return bad("hash-value is not 32 bytes")
	}
	l.Name = name
	copy(l.Measurement[:], value)
	return l, nil
}

// appLayer answers ApplicationEvidence on a version-3 claims set: the "app"
// layer's measurement. An image without an application has no "app" layer,
// and the firmware's hash is never answered in its place.
func (c uccsClaims) appLayer() ([ApplicationEvidenceLen]byte, error) {
	set, err := c.deviceLayers()
	if err != nil {
		return [ApplicationEvidenceLen]byte{}, err
	}
	for _, l := range set.Layers {
		if l.Name == layerApp {
			return l.Measurement, nil
		}
	}
	return [ApplicationEvidenceLen]byte{}, evidenceErr(`no "app" layer: the image links no application`)
}
