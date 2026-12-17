// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package tfw

import (
	"bytes"
	"fmt"
)

// Claim keys of the version-3 claims set (src/caps/uccs_v3.c,
// docs/manifest-device-layers/adr-claims-layout.md decisions 2 and 3).
const (
	claimOEMID   = 258 // oemid, RFC 9711 section 4.2.3: a PEN, unsigned
	claimHWModel = 259 // hwmodel, RFC 9711 section 4.2.4: a byte string
	// oemidPEN is the only oemid a version-3 claims set carries: the
	// project's Private Enterprise Number, a CBOR unsigned integer (ADR
	// decision 3).
	oemidPEN = 29377
	// hwmodelLen is the length of every hwmodel the device writes (ADR
	// decision 3's size table): exactly 8 bytes.
	hwmodelLen = 8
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
	coTagVersion      = 12
	coSoftwareVersion = 13
	coEntityName      = 31
	coRole            = 33
	coFile            = 17
	// roleTagCreator is RFC 9393's tag-creator role (section 4.2).
	roleTagCreator = 1
	// tagIDLen is the tag-id's length: a 16-byte UUID (ADR decision 2).
	tagIDLen = 16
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
// The set must be complete: oemid is PEN 29377, hwmodel is exactly 8 bytes,
// the CoSWID carries tag-id, tag-version, software-name, entity and
// software-version, and the layers include "fw". An incomplete set is an
// *EvidenceError, never a partial result.
//
// A version-1 or version-2 claims set (no oemid) is refused: its one file,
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

// deviceLayers reads the root and the layers of a decoded version-3 claims
// set.
func (c uccsClaims) deviceLayers() (DeviceLayerSet, error) {
	var out DeviceLayerSet
	o, ok := c.claims[claimOEMID]
	if !ok {
		return out, evidenceErr("no oemid (258): a version-1 or version-2 claims set names no layers")
	}
	if out.OEMID, ok = o.(uint64); !ok {
		return out, evidenceErr("oemid (258) is not an unsigned integer")
	}
	if out.OEMID != oemidPEN {
		return DeviceLayerSet{}, evidenceErr(fmt.Sprintf("oemid (258) is %d, not PEN %d", out.OEMID, oemidPEN))
	}
	hw, ok := c.claims[claimHWModel].([]byte)
	if !ok || len(hw) != hwmodelLen {
		return DeviceLayerSet{}, evidenceErr("hwmodel (259) is not a byte string of exactly 8 bytes")
	}
	out.HWModel = bytes.Clone(hw)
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
		return out, evidenceErr("evidence is not exactly a file item (17)")
	}
	var entries []any
	switch f := files.(type) {
	case map[uint64]any:
		entries = []any{f}
	case []any:
		if len(f) < 2 {
			return out, evidenceErr("file (17) is an array of fewer than two entries (RFC 9393 one-or-more)")
		}
		entries = f
	default:
		return out, evidenceErr("file (17) is neither a file-entry nor an array of them")
	}
	out.Layers = make([]Layer, 0, len(entries))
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
		out.Layers = append(out.Layers, l)
	}
	if _, ok := seen[layerFW]; !ok {
		return DeviceLayerSet{}, evidenceErr(`no "fw" layer: every version-3 set measures the firmware`)
	}
	return out, nil
}

// coswidIdentity checks the evidence CoSWID's identity items, each required
// and shaped as the device writes it (ADR decision 2, RFC 9393): tag-id (0) a
// 16-byte UUID, software-name (1) and software-version (13) non-empty text,
// entity (2) {entity-name (31) non-empty text, role (33) tag-creator}, and
// tag-version (12) an unsigned integer.
func coswidIdentity(coswid map[uint64]any) error {
	if id, ok := coswid[coTagID].([]byte); !ok || len(id) != tagIDLen {
		return evidenceErr("CoSWID tag-id (0) is not a 16-byte UUID")
	}
	if _, ok := coswid[coTagVersion].(uint64); !ok {
		return evidenceErr("CoSWID tag-version (12) is not an unsigned integer")
	}
	if name, ok := coswid[coSoftwareName].(string); !ok || name == "" {
		return evidenceErr("CoSWID software-name (1) is not non-empty text")
	}
	entity, ok := coswid[coEntity].(map[uint64]any)
	if !ok {
		return evidenceErr("CoSWID entity (2) is not an entity map")
	}
	if name, ok := entity[coEntityName].(string); !ok || name == "" {
		return evidenceErr("CoSWID entity (2) has no non-empty entity-name (31)")
	}
	if role, ok := entity[coRole].(uint64); !ok || role != roleTagCreator {
		return evidenceErr("CoSWID entity (2) role (33) is not tag-creator (1)")
	}
	if v, ok := coswid[coSoftwareVersion].(string); !ok || v == "" {
		return evidenceErr("CoSWID software-version (13) is not non-empty text")
	}
	return nil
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
	v, err := cborDecode(tag)
	if err != nil {
		return nil, evidenceErr("CoSWID: " + err.Error())
	}
	coswid, ok := v.(map[uint64]any)
	if !ok {
		return nil, evidenceErr("CoSWID is not a map")
	}
	return coswid, nil
}

// fileLayer reads file-entry i: exactly a non-empty fs-name (24) and a
// sha-256 hash (7), [1, 32 bytes].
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
