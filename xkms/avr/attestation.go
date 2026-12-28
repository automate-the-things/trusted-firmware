// Copyright (c) 2026 Jeremy Hahn
// Copyright (c) 2026 Automate The Things, LLC
//
// This file is part of go-xkms.
//
// go-xkms is dual-licensed:
//
// 1. GNU Affero General Public License v3.0 (AGPL-3.0)
//    See LICENSE file or visit https://www.gnu.org/licenses/agpl-3.0.html
//
// 2. Commercial License
//    Contact licensing@automatethethings.com for commercial licensing options.

package avr

import (
	"bytes"
	"context"
	"crypto/x509"
	"errors"
	"strconv"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"

	"github.com/jeremyhahn/go-xkms/pkg/attestation/dice"
	"github.com/jeremyhahn/go-xkms/pkg/attestation/truststore"
	"github.com/jeremyhahn/go-xkms/pkg/errs"
	"github.com/jeremyhahn/go-xkms/pkg/types"
)

// Compile-time interface check.
var _ types.AttestingKeyProvider = (*Backend)(nil)

// FormatDICE is the attestation format this backend produces: an X.509 alias
// certificate whose tcg-dice-UCCS-evidence extension carries the verifier's
// challenge. It is the string pkg/acme/challenges/device-attest-01 uses for the
// same evidence, so a caller routing on format need not learn a second name.
const FormatDICE = "dice"

// AttestationConfig configures what an attestation must prove.
type AttestationConfig struct {
	// TrustStore names the roots an alias certificate must descend from.
	//
	// Optional, and the shape of the decision rather than an oversight. A
	// device on a bench has nowhere to anchor to and its certificate is still
	// worth collecting; a device enrolling with a CA is anchored by the CA,
	// which holds the roots and is not this process. When it is nil and
	// DeviceIDKey is set, the provisioned key anchors the evidence instead
	// (Attestation.Anchored true, with no root behind it). When both are nil,
	// AttestKey still checks everything that does not need an anchor -- the
	// challenge, the curve, the signature algorithm -- and reports Anchored
	// false so a caller cannot mistake one for the other; a version-2 claims
	// set is then refused (dice.ErrClaimsSetV2Unanchored), because go-xkms
	// never accepts one unanchored.
	TrustStore *truststore.Config `yaml:"trust_store" json:"trust_store"`

	// Intermediates are DER certificates between the device's alias
	// certificate and a root: the DeviceID certificate, an embedded CA. The
	// device does not send them -- it has nowhere to keep them -- so an
	// operator supplies them here.
	Intermediates [][]byte `yaml:"intermediates" json:"intermediates"`

	// DeviceIDKey is the device's provisioned DeviceID public key, a DER
	// SubjectPublicKeyInfo: the key the provisioning record holds and the
	// one that signs the alias certificate. When it is set, AttestKey checks
	// the alias certificate is signed by exactly this key
	// (dice.VerifyOptions.LeafSignerKey), which anchors the chain in place of
	// a trust store -- device-attest-01's raw-key path. go-xkms refuses a
	// version-2 claims set (the one carrying the security-event record
	// digest) from a chain anchored by neither, so a device minting one needs
	// a trust store or this key.
	DeviceIDKey []byte `yaml:"device_id_key" json:"device_id_key"`

	// PermittedFlags are the operational states the verify tolerates, passed
	// to dice.VerifyOptions.PermittedFlags unchanged. The zero value permits
	// none, so a software root, which reports notSecure, is refused unless
	// the caller permits it. Fleet policy belongs to the relying party: this
	// adapter adds no default and no switch on the crypto tier.
	PermittedFlags dice.OperationalFlags `yaml:"permitted_flags" json:"permitted_flags"`

	// NetworkLink says the backend's device is reached over a network link
	// (Ethernet, the TCP transport) rather than serial. The network link's
	// allow-list (src/proto/link_eth.h; docs/SPEC.md, ethernet-transport)
	// admits only the attestation, enrolment and OTA commands, so the
	// security-event record read, HSM_RECORD_READ (0x7C), stays serial-only
	// and the device refuses it there. With NetworkLink set, AttestKey cannot
	// deliver the record a version-2 claims set describes, so it refuses
	// such evidence with ErrSecurityEventsUnavailable unless CertificateOnly
	// is also set; the record is read over serial (tfwctl hsm-records).
	// Unset, a version-2 claims set is answered with the record beside it.
	NetworkLink bool `yaml:"network_link" json:"network_link"`

	// CertificateOnly says the caller asks for the attested certificate
	// alone -- an enrolment, which needs the verified chain and claims but
	// not the security-event record -- and accepts Attestation.SecurityEvents
	// nil for version-2 evidence. AttestKey then reads no record on any link;
	// the version-2 claims set is still verified whole by dice.Verify, digest
	// claim included. Unset, a version-2 claims set is answered with the
	// record beside it, or refused where the link cannot carry the read
	// (NetworkLink): the record travels beside the envelope (docs/SPEC.md).
	CertificateOnly bool `yaml:"certificate_only" json:"certificate_only"`
}

// Attestation is what the device answered and what this host made of it.
type Attestation struct {
	// Format is FormatDICE.
	Format string

	// Certificate is the parsed alias certificate the device minted for this
	// challenge.
	Certificate *x509.Certificate

	// CertificateDER is the same certificate as the device sent it. Kept
	// because a relaying gateway must forward the device's bytes verbatim
	// rather than re-encode them: a re-encoding is a different document, and
	// the signature is over the original.
	CertificateDER []byte

	// Chain is the alias chain dice.Verify checked, leaf first, as DER: the
	// device's bytes (CertificateDER) followed by the configured
	// AttestationConfig.Intermediates in their order -- the DeviceID
	// certificate first, where there is one. It is the x5c of a
	// device-attest-01 "dice" statement, in the form go-xkms's
	// VerifyAKCertificateChain reads it. With no intermediates configured it
	// is the leaf alone, the chain a device that keeps no certificate of its
	// own presents. Each entry is a copy, so a caller that edits it cannot
	// alter what the next attestation hands over.
	Chain [][]byte

	// Claims is the decoded CWT claims set from the leaf's
	// tcg-dice-UCCS-evidence extension. Its Nonce is the challenge that was
	// matched; Other carries every claim this profile does not model -- the
	// ueid at key 256 and the measurement at key 273, the application's
	// evidence or, where no application supplies any, the firmware's own
	// measurement -- as the raw CBOR the device encoded, so a caller reads
	// exactly what the device said. go-xkms reads 273 itself, at finalize.
	Claims *dice.ClaimsSet

	// ApplicationEvidence is the 32-byte value claim 273 carries for its one
	// file, "app": the application's evidence, or the firmware's measurement
	// where no application supplies any. It is decoded by sdk/go
	// (tfw.AliasUCCS, tfw.ApplicationEvidence), the owner of the claim format,
	// so the adapter and every other sdk/go reader agree on what the device
	// said. A claim 273 sdk/go refuses refuses the attestation.
	ApplicationEvidence [tfw.ApplicationEvidenceLen]byte

	// Ueid is the device's unique identifier, type byte included, read by
	// dice.DeviceUeid. The AVR profile states it as CWT claim 256 inside the
	// evidence extension rather than as a tcg-dice-Ueid extension; Claims.Other
	// carries the same claim as the raw CBOR the device encoded.
	Ueid []byte

	// Nonce is the challenge this host issued, echoed and verified.
	Nonce []byte

	// AttestLevel is what the device's crypto tier establishes, stamped from
	// the same one place every other answer here takes it from.
	AttestLevel types.AttestLevel

	// CryptoTier is the tier verbatim, for a caller recording what the device
	// said rather than this host's classification of it.
	CryptoTier tfw.CryptoTier

	// Anchored reports whether the certificate was anchored, which it is in
	// one of two ways: its chain verified to a root in TrustStore, or (with
	// AttestationConfig.DeviceIDKey set) the alias leaf carries exactly the
	// provisioned DeviceID key and is signed by it -- the raw-key path, which
	// proves the device holds the provisioned key, not that any root vouched
	// for it. False means neither a trust store nor a DeviceID key was
	// configured -- never that anchoring was attempted and failed, which
	// refuses. A version-2 claims set (one carrying the security-event record
	// digest) is refused outright when unanchored, so Anchored false only
	// ever accompanies version-1 evidence.
	Anchored bool

	// SecurityEvents is the device's security-event record, read under the
	// same hold of the wire as the certificate and checked against the
	// Detached Submodule Digest its claims set carries (submods "a6"). Nil
	// for a version-1 device: a claims set without submods is no record, and
	// no HSM_RECORD_READ frame is sent.
	SecurityEvents *SecurityEventRecord
}

// AttestKey asks the device to mint an alias certificate carrying the
// challenge, and checks what it answered.
//
// The challenge is 32 bytes and it is SHA-256 of the ACME key authorization.
// Compute it with deviceattest01.DICENonce, which exists so a device, a
// provisioning tool and a test cannot each hash something slightly different --
// a trailing newline, the token rather than the whole authorization -- and
// produce a mismatch whose cause is invisible from either end. THIS FUNCTION
// DOES NOT HASH: a caller that passed a raw key authorization would be refused
// for its width rather than quietly enrolled against something else.
//
// What is checked, in order, and every one of them refuses:
//
//  1. The challenge is the enrolment width. Refused here, before a frame is
//     built, because the device's other nonce is 16 bytes and a device handed
//     the shorter one cannot tell it was truncated.
//  2. The key is addressed by KeyCN and the device has a key (hasDeviceKey).
//  3. The device's CAPS advertise attestation and its tier can attest.
//  4. The bytes parse as a certificate.
//  5. dice.Verify, in one call: the device-signed leaf's key is on P-256 and
//     its signature is ECDSA-SHA256 (the element holds a key on no other
//     curve and makes no other signature, so anything else was not minted by
//     that hardware), its tcg-dice-UCCS-evidence extension is readable, the
//     eat_nonce claim is the challenge this host issued (a DICE device has no
//     clock: this nonce is the only thing separating a live answer from a
//     replayed recording, and it is compared in constant time), the
//     operational flags are within PermittedFlags, and, when roots are
//     configured, the certificate descends from one.
//  6. Claim 273, the application evidence, decodes through sdk/go.
//
// The nonce check is NOT conditional on anything. Anchoring is, because roots
// belong to whoever configured them and a bench device has none; Anchored says
// which happened.
func (b *Backend) AttestKey(ctx context.Context, attrs *types.KeyAttributes, nonce []byte) (interface{}, error) {
	if b.closed.Load() {
		return nil, ErrBackendClosed
	}
	if attrs == nil {
		return nil, ErrInvalidKeyAttributes
	}
	if attrs.CN != b.config.KeyCN {
		return nil, &errs.Detail{Err: ErrUnknownKey, Detail: attrs.CN}
	}
	if len(nonce) != tfw.AliasNonceLen {
		return nil, &errs.Detail{
			Err: ErrInvalidNonce,
			Detail: "expected " + strconv.Itoa(tfw.AliasNonceLen) +
				" bytes from deviceattest01.DICENonce, got " + strconv.Itoa(len(nonce)),
		}
	}
	if !b.hasDeviceKey() {
		return nil, ErrNoDeviceKey
	}
	// The cached CAPS answers before a frame does, so AttestKey agrees with
	// Capabilities().Attestation and sends nothing it knows will be refused.
	// It keeps the distinction the device's own answer would give: no
	// attestation command is a build to change, the command without an alias
	// certificate on a P-256 signer is a part or tier to change. CAPS can be
	// stale only across a reflash, and then the device's refusal still maps
	// below.
	if !b.caps.Has(tfw.FeatureAttest) {
		return nil, &errs.Detail{Err: ErrCommandUnavailable, Detail: "CAPS reports no attestation command"}
	}
	if !b.canAttest() {
		return nil, &errs.Detail{
			Err:    ErrUnsupportedByDevice,
			Detail: "CAPS reports no alias certificate on an ECDSA P-256 signer",
		}
	}

	// Held across the WHOLE of AttestCert, which is several Do calls: the
	// device regenerates its pages for each nonce and keeps no copy, so a
	// second attestation interleaved between two page reads would splice two
	// certificates together.
	//
	// The deadline is set AFTER the wire is acquired, not before: see the
	// comment in Backend.Identity. It matters more here than anywhere else,
	// because AttestCert is the multi-frame exchange every other caller is
	// queued behind.
	//
	// The security-event record is read under the same hold: the certificate
	// carries the record's digest as of its mint, and nothing else may reach
	// the device between the two. The record can still move under the read
	// (the engine appends in the device's own loop), so a mismatch retakes the
	// pair, certificate then record, once, and a second refuses.
	if err := b.lockWire(); err != nil {
		return nil, err
	}
	defer b.unlockWire()
	att, err := b.attestPair(ctx, nonce)
	if errors.Is(err, errRecordMoved) {
		att, err = b.attestPair(ctx, nonce)
		if errors.Is(err, errRecordMoved) {
			return nil, &errs.Joined{Lead: ErrSecurityEventMismatch, Cause: err}
		}
	}
	if err != nil {
		return nil, err
	}
	return att, nil
}

// attestPair takes one certificate for nonce and, when its verified claims set
// carries a security-event digest, the record beside it. The caller holds
// b.wire. Each exchange has its own RequestTimeout.
func (b *Backend) attestPair(ctx context.Context, nonce []byte) (*Attestation, error) {
	cctx, cancel := context.WithTimeout(ctx, b.config.RequestTimeout)
	der, err := b.device.AttestCert(cctx, nonce)
	cancel()
	if err != nil {
		return nil, deviceError(err)
	}
	att, err := b.checkAliasCertificate(der, nonce)
	if err != nil {
		return nil, err
	}
	// The digest is read from the claims set dice.Verify has just verified,
	// by sdk/go, which owns the claim format.
	uccs, err := tfw.AliasUCCS(der)
	if err != nil {
		return nil, err
	}
	claim, ok, err := tfw.SecurityEventDigest(uccs)
	if err != nil {
		return nil, err
	}
	if !ok || b.certificateOnly() {
		return att, nil
	}
	if b.networkLink() {
		return nil, &errs.Detail{
			Err:    ErrSecurityEventsUnavailable,
			Detail: "the network link carries no HSM_RECORD_READ; set CertificateOnly for an enrolment, or read the record over serial",
		}
	}
	rctx, cancel := context.WithTimeout(ctx, b.config.RequestTimeout)
	defer cancel()
	rec, err := b.readSecurityEventRecord(rctx, claim)
	if err != nil {
		return nil, err
	}
	att.SecurityEvents = rec
	return att, nil
}

// networkLink reports AttestationConfig.NetworkLink: the device is reached
// over the network link, whose allow-list carries no HSM_RECORD_READ.
func (b *Backend) networkLink() bool {
	return b.config != nil && b.config.Attestation != nil && b.config.Attestation.NetworkLink
}

// certificateOnly reports AttestationConfig.CertificateOnly: the caller asks
// for the attested certificate without the security-event record.
func (b *Backend) certificateOnly() bool {
	return b.config != nil && b.config.Attestation != nil && b.config.Attestation.CertificateOnly
}

// checkAliasCertificate is everything that happens after the bytes arrive.
//
// Separated from the round trip so the checks are one readable sequence, and
// so a test can drive them against the frozen certificate the firmware's own
// vectors pin without standing up a device.
func (b *Backend) checkAliasCertificate(der, nonce []byte) (*Attestation, error) {
	leaf, err := x509.ParseCertificate(der)
	if err != nil {
		return nil, &errs.Joined{Lead: ErrMalformedCertificate, Cause: err}
	}

	// dice.Verify does all of it: the P-256 device-residency constraint, the
	// chain, the nonce in constant time, the operational flags and the UEID.
	//
	// This used to be an open-coded sequence here, because dice.Verify demanded
	// a DiceTcbInfo extension and the AVR alias certificate then carried only
	// tcg-dice-UCCS-evidence. That was the verifier being wrong rather than the
	// device: r23 section 6.1.4 says UCCS "MAY be used in addition to or in
	// place of DiceTcbInfoSeq or DiceTcbInfo". Fixed there, so the long way
	// round is gone and there is one implementation of what DICE evidence means.
	// The alias certificate now carries a TCG DiceTcbInfo beside the UCCS
	// evidence (#213).
	// The raw-key path anchors on the provisioned DeviceID key twice, as
	// go-xkms's verifier does: the leaf carries exactly that key, and is
	// signed by it (LeafSignerKey below). A leaf the pinned key signed over
	// some other subject key is not the device's.
	if b.deviceIDKey != nil && !bytes.Equal(leaf.RawSubjectPublicKeyInfo, b.deviceIDSPKI) {
		return nil, ErrDeviceIDKeyMismatch
	}
	chain := append([]*x509.Certificate{leaf}, b.intermediateCerts...)
	opts := dice.VerifyOptions{
		ExpectedNonce: nonce,
		TrustedRoots:  b.roots,
		// The alias certificate is signed by the DeviceID key, which is in the
		// same element. That is a fact about THIS profile and nothing in the
		// chain states it: the DeviceID certificate belongs to whoever
		// provisioned the part, so the ordinary chain here is the alias leaf
		// alone or a DeviceID intermediate carrying no DICE extension of its
		// own. dice.Verify checks a signature algorithm on what a
		// device-resident key signed, which in both shapes is no certificate at
		// all -- so without this an alias signed with ECDSA-SHA384 would pass a
		// backend whose documentation promises the one algorithm the element
		// emits.
		RequireDeviceSignedLeaf: true,
		LeafSignerKey:           b.deviceIDKey,
	}
	if b.config != nil && b.config.Attestation != nil {
		opts.PermittedFlags = b.config.Attestation.PermittedFlags
	}
	evidence, err := dice.Verify(chain, &opts)
	if err != nil {
		return nil, err
	}

	// Claim 273 is read from the claims dice.Verify verified, by the decoder
	// go-xkms's enrolment server applies to the same claim
	// (dice.ApplicationEvidence): a CoSWID that server refuses -- a producer
	// field missing, file keys out of canonical order -- is refused here too,
	// never reported anchored for an enrolment that would then fail.
	var claim273 []byte
	if evidence.Claims != nil {
		claim273 = evidence.Claims.Other[dice.ClaimMeasurements]
	}
	value, err := dice.ApplicationEvidence(claim273)
	if err != nil {
		return nil, &errs.Joined{Lead: ErrMalformedCertificate, Detail: "claim 273", Cause: err}
	}
	var measurement [tfw.ApplicationEvidenceLen]byte
	if copy(measurement[:], value) != len(measurement) || len(value) != len(measurement) {
		return nil, &errs.Joined{Lead: ErrMalformedCertificate, Detail: "claim 273", Cause: dice.ErrMeasurementsShape}
	}

	// Not fatal, and deliberately so -- see the identical fail-safe-to-
	// unattested comment where AttestLevel is first read in NewBackend. The
	// DICE chain above has already proved this evidence is genuine; a crypto
	// tier this host cannot yet classify only degrades the reported trust
	// level to Unattested, it does not invalidate the attestation itself.
	level, err := b.AttestLevel()
	if err != nil {
		b.logger.Warn("device reports a crypto tier this host cannot classify",
			"crypto_tier", uint8(b.caps.CryptoTier),
			"error", err,
		)
	}
	echoed := make([]byte, len(nonce))
	copy(echoed, nonce)

	return &Attestation{
		Format:              FormatDICE,
		Certificate:         leaf,
		CertificateDER:      der,
		Chain:               chainDER(der, b.intermediateCerts),
		Claims:              evidence.Claims,
		ApplicationEvidence: measurement,
		Ueid:                evidence.Ueid,
		Nonce:               echoed,
		AttestLevel:         level,
		CryptoTier:          b.caps.CryptoTier,
		// Whether anchoring RAN, never conflated with whether it passed: a
		// chain from an unknown issuer with roots configured is refused above,
		// not reported here with Anchored false.
		Anchored: b.roots != nil || b.deviceIDKey != nil,
	}, nil
}

// chainDER returns the chain dice.Verify was given, leaf first, as DER copies.
// An intermediate's Raw is the DER it was configured with: crypto/x509 keeps the
// parsed bytes verbatim, so this hands over what the operator supplied, never a
// re-encoding.
func chainDER(leaf []byte, intermediates []*x509.Certificate) [][]byte {
	chain := make([][]byte, 0, 1+len(intermediates))
	chain = append(chain, bytes.Clone(leaf))
	for _, cert := range intermediates {
		chain = append(chain, bytes.Clone(cert.Raw))
	}
	return chain
}
