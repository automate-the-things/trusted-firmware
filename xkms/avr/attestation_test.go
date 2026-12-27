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
	"crypto/ecdsa"
	"crypto/ed25519"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/asn1"
	"encoding/hex"
	"encoding/pem"
	"log/slog"
	"math/big"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"

	deviceattest01 "github.com/jeremyhahn/go-xkms/pkg/acme/challenges/device-attest-01"
	"github.com/jeremyhahn/go-xkms/pkg/attestation"
	"github.com/jeremyhahn/go-xkms/pkg/attestation/dice"
	"github.com/jeremyhahn/go-xkms/pkg/attestation/truststore"
	"github.com/jeremyhahn/go-xkms/pkg/types"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

// ------------------------------------------------- the bytes a real device emits

// The attested key and the identity of a real device's certificate, judged by
// the same gate the device-attest-01 carrier applies at finalization
// (attestation.VerifyInvariants over the alias leaf) and the same identity
// reader its handler uses. Transport-independent on purpose: it holds whether
// the evidence arrives by a challenge dial or in a challenge response.
//
// The vector's private key is not published and the element never releases
// one, so there is no CSR a test could sign with it. The gate compares the
// CSR's SubjectPublicKeyInfo, so the SPKI is what is exercised; the CSR
// self-signature check in BindCSRKey is covered by binding_test.go.
func TestRealDeviceCertificateBindsOnlyItsOwnKeyAndNamesItsDevice(t *testing.T) {
	der, err := hex.DecodeString(vecAliasCertHex)
	require.NoError(t, err)
	nonce, err := hex.DecodeString(vecAliasCertNonceHex)
	require.NoError(t, err)
	leaf, err := x509.ParseCertificate(der)
	require.NoError(t, err)

	evidence := func(spki []byte, challenge []byte) *attestation.Evidence {
		return &attestation.Evidence{
			Format:            attestation.FormatDICE,
			Leaf:              leaf,
			SubjectSPKI:       spki,
			ExpectedChallenge: challenge,
		}
	}

	t.Run("binds the attested key", func(t *testing.T) {
		require.NoError(t, attestation.VerifyInvariants(evidence(leaf.RawSubjectPublicKeyInfo, nonce)))
	})

	t.Run("refuses a different key", func(t *testing.T) {
		other, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
		require.NoError(t, err)
		spki, err := x509.MarshalPKIXPublicKey(&other.PublicKey)
		require.NoError(t, err)

		err = attestation.VerifyInvariants(evidence(spki, nonce))
		assert.ErrorIs(t, err, attestation.ErrKeyNotBound)
	})

	t.Run("refuses another challenge", func(t *testing.T) {
		stale := bytes.Clone(nonce)
		stale[0] ^= 0xFF
		err := attestation.VerifyInvariants(evidence(leaf.RawSubjectPublicKeyInfo, stale))
		assert.ErrorIs(t, err, attestation.ErrStaleEvidence)
	})

	t.Run("names the device by its ueid", func(t *testing.T) {
		identity, err := deviceattest01.DeviceIdentityFromCertificate(deviceattest01.FormatDICE, leaf)
		require.NoError(t, err)
		assert.Equal(t, vecAliasCertUeidHex, identity)
		assert.NotEqual(t, "01"+strings.Repeat("00", 16), identity,
			"an order for another device's identifier must not match")
	})
}

// The one test that proves this package verifies the firmware rather than its
// own idea of the firmware: the certificate is the frozen vector
// trusted-firmware pins its own C implementation against.
func TestAttestKeyVerifiesTheCertificateARealDeviceEmits(t *testing.T) {
	der, err := hex.DecodeString(vecAliasCertHex)
	require.NoError(t, err)
	nonce, err := hex.DecodeString(vecAliasCertNonceHex)
	require.NoError(t, err)
	require.Len(t, nonce, tfw.AliasNonceLen)

	link := secureElementLink().answerAttestCert(der)
	b := newTestBackend(t, link)

	result, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.NoError(t, err)

	att, ok := result.(*Attestation)
	require.True(t, ok)
	assert.Equal(t, FormatDICE, att.Format)
	assert.Equal(t, der, att.CertificateDER, "a gateway forwards the device's bytes verbatim")
	assert.Equal(t, [][]byte{der}, att.Chain, "no intermediates configured: the chain is the leaf alone")
	assert.Equal(t, nonce, att.Claims.Nonce)
	assert.Equal(t, types.AttestLevelHardware, att.AttestLevel)
	assert.Equal(t, tfw.CryptoSecureElement, att.CryptoTier)
	assert.False(t, att.Anchored, "no roots were configured")
	assert.Equal(t, "tfw Alias", att.Certificate.Subject.CommonName)

	// The ueid and the firmware measurement travel as CWT claims inside the
	// UCCS extension, not as X.509 extensions, so they reach a caller through
	// Claims.Other as the raw CBOR the device encoded.
	ueid, ok := att.Claims.Other[256]
	require.True(t, ok, "the claims set carries a ueid at CWT key 256")
	assert.Contains(t, hex.EncodeToString(ueid), vecAliasCertUeidHex)
	assert.Contains(t, att.Claims.Other, int64(273), "and a measurement at key 273")

	// sdk/go decodes that measurement: the 32 bytes reported are the
	// hash-value the device encoded in claim 273.
	assert.NotEqual(t, [tfw.ApplicationEvidenceLen]byte{}, att.ApplicationEvidence)
	assert.True(t, bytes.Contains(att.Claims.Other[273], att.ApplicationEvidence[:]),
		"the measurement is the one claim 273 carries")

	// The identity is that same claim, read by dice.DeviceUeid, because this
	// certificate has no tcg-dice-Ueid extension to read it from. Before that
	// reader existed the device-attest-01 identity gate refused this device.
	assert.Equal(t, vecAliasCertUeidHex, hex.EncodeToString(att.Ueid))
	identity, err := deviceattest01.DeviceIdentityFromCertificate(deviceattest01.FormatDICE, att.Certificate)
	require.NoError(t, err)
	assert.Equal(t, vecAliasCertUeidHex, identity)
}

// TestCheckAliasCertificate_UnknownCryptoTierFailsSafeAndLogs proves that
// checkAliasCertificate does not silently discard AttestLevel's error for a
// crypto tier this host cannot classify: a cryptographically valid DICE chain
// still comes back with AttestLevel stamped Unattested (the safe direction)
// rather than the whole attestation being refused, and the reason is logged
// rather than lost (go-xkms#1347).
//
// hasDeviceKey already refuses AttestKey for an unclassified tier through the
// public entry point, so this drives checkAliasCertificate directly -- the
// step that runs strictly after the chain is proved genuine -- to pin the
// fallback for any future caller that reaches it without that guard.
func TestCheckAliasCertificate_UnknownCryptoTierFailsSafeAndLogs(t *testing.T) {
	der, err := hex.DecodeString(vecAliasCertHex)
	require.NoError(t, err)
	nonce, err := hex.DecodeString(vecAliasCertNonceHex)
	require.NoError(t, err)

	var buf bytes.Buffer
	b := &Backend{
		logger: slog.New(slog.NewTextHandler(&buf, nil)),
		caps:   tfw.Caps{CryptoTier: tfw.CryptoTier(9)},
	}

	att, err := b.checkAliasCertificate(der, nonce)
	require.NoError(t, err, "an unclassified crypto tier must not fail an otherwise-valid attestation")
	assert.Equal(t, types.AttestLevelUnattested, att.AttestLevel,
		"the attestation must fail safe to Unattested rather than assume a level")
	assert.Contains(t, buf.String(), "device reports a crypto tier this host cannot classify",
		"AttestLevel's error must be logged instead of discarded")
}

// The device's own certificate must page across the wire and reassemble byte
// for byte: 504 bytes is nine pages of 60, and the last one is short.
func TestAttestKeyReassemblesAPagedCertificate(t *testing.T) {
	der, err := hex.DecodeString(vecAliasCertHex)
	require.NoError(t, err)
	nonce, err := hex.DecodeString(vecAliasCertNonceHex)
	require.NoError(t, err)

	link := secureElementLink().answerAttestCert(der)
	b := newTestBackend(t, link)

	result, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.NoError(t, err)

	assert.Len(t, result.(*Attestation).CertificateDER, 504)
	assert.Equal(t, der, result.(*Attestation).CertificateDER, "the pages reassemble byte for byte")
	attestRequests := 0
	for _, req := range link.requests {
		if req.Cmd() == tfw.CmdAttestCert {
			attestRequests++
		}
	}
	assert.Equal(t, 9, attestRequests, "504 bytes is nine pages of sixty")
}

// ------------------------------------------------------------------ the nonce

// The challenge is SHA-256 of the ACME key authorization, and this package must
// not compute it: deviceattest01.DICENonce is the one place that hashing
// happens, so a device, a provisioning tool and a test cannot each hash
// something slightly different.
func TestAttestKeyTakesTheNonceItIsGivenAndDoesNotHashIt(t *testing.T) {
	const keyAuth = "sometoken.YWJjZGVmZ2hpamtsbW5vcHFyc3R1dnd4eXowMTIzNDU2Nzg5"
	nonce := deviceattest01.DICENonce(keyAuth)
	require.Len(t, nonce, tfw.AliasNonceLen)

	device := newAliasDevice(t)
	link := secureElementLink().answerAttestCert(device.mint(t, nonce))
	b := newTestBackend(t, link)

	result, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.NoError(t, err)

	// What reached the device is the nonce the caller supplied, unchanged. A
	// backend that hashed again would have sent SHA-256 of the digest.
	var sent []byte
	for _, req := range link.requests {
		if req.Cmd() == tfw.CmdAttestCert && len(req.Payload) == tfw.AliasNonceLen {
			sent = req.Payload
		}
	}
	assert.Equal(t, nonce, sent)
	assert.Equal(t, nonce, result.(*Attestation).Nonce)
}

// The attestation keeps its own copy of the challenge. A caller that reuses
// its nonce buffer for the next order must not rewrite the nonce an earlier
// attestation reports it answered.
func TestAttestKeyKeepsItsOwnCopyOfTheNonce(t *testing.T) {
	device := newAliasDevice(t)
	nonce := bytes.Repeat([]byte{0x5A}, tfw.AliasNonceLen)
	want := bytes.Clone(nonce)

	b := newTestBackend(t, secureElementLink().answerAttestCert(device.mint(t, nonce)))
	result, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.NoError(t, err)

	for i := range nonce {
		nonce[i] = 0
	}
	assert.Equal(t, want, result.(*Attestation).Nonce)
}

// The device's two nonces are different widths on purpose. Sixteen bytes is
// runtime freshness in the evidence frame; a device handed it as an enrolment
// challenge cannot tell it was truncated, so it is refused here.
func TestAttestKeyRefusesTheEvidenceFrameNonceWidth(t *testing.T) {
	link := secureElementLink()
	b := newTestBackend(t, link)
	before := len(link.requests)

	for _, n := range []int{0, tfw.AttestNonceLen, 31, 33, 64} {
		_, err := b.AttestKey(context.Background(),
			&types.KeyAttributes{CN: DefaultKeyCN}, make([]byte, n))

		require.ErrorIs(t, err, ErrInvalidNonce, "width %d", n)
		assert.Contains(t, err.Error(), "DICENonce",
			"the message names the function that produces the right value")
	}
	assert.Len(t, link.requests, before, "a wrong width costs no round trip")
}

// The nonce is the only thing separating a live answer from a replayed
// recording, because the device has no clock. A certificate that echoes a
// different challenge is refused, however well formed it is.
func TestAttestKeyRefusesAReplayedCertificate(t *testing.T) {
	device := newAliasDevice(t)
	yesterday := make([]byte, tfw.AliasNonceLen)
	yesterday[0] = 0xAA
	today := make([]byte, tfw.AliasNonceLen)
	today[0] = 0xBB

	link := secureElementLink().answerAttestCert(device.mint(t, yesterday))
	b := newTestBackend(t, link)

	_, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, today)

	assert.ErrorIs(t, err, dice.ErrNonceMismatch)
}

// A certificate that carries no tcg-dice-UCCS-evidence extension, and so no
// eat_nonce claim, does not verify on that account. There is no fallback to
// another field for the challenge.
func TestAttestKeyRefusesACertificateWithNoEvidenceExtension(t *testing.T) {
	device := newAliasDevice(t)
	nonce := make([]byte, tfw.AliasNonceLen)

	link := secureElementLink().answerAttestCert(device.mintWithout(t))
	b := newTestBackend(t, link)

	_, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)

	assert.ErrorIs(t, err, dice.ErrUccsEvidenceNotFound)
}

// -------------------------------------------------------------- device residency

// Bytes that do not parse as X.509 are refused as a malformed certificate,
// before any DICE check runs.
//
// Device residency is enforced by dice.Verify and tested there. What this
// package still owes is proof that the constraint survives the WHOLE path --
// paged off a device, parsed, and refused -- which is
// TestAttestKeyRefusesANonP256CertificateEndToEnd below. The two unit tests
// that drove the backend's own checkDeviceResident went with the function.
func TestAttestKeyRefusesBytesThatAreNotACertificate(t *testing.T) {
	link := secureElementLink().answerAttestCert([]byte("this is not DER at all, not even close"))
	b := newTestBackend(t, link)

	_, err := b.AttestKey(context.Background(),
		&types.KeyAttributes{CN: DefaultKeyCN}, make([]byte, tfw.AliasNonceLen))

	assert.ErrorIs(t, err, ErrMalformedCertificate)
}

// ------------------------------------------------------------------- anchoring

func TestAttestKeyAnchorsAgainstConfiguredRoots(t *testing.T) {
	device := newAliasDevice(t)
	nonce := make([]byte, tfw.AliasNonceLen)
	nonce[0] = 0x7F

	link := secureElementLink().answerAttestCert(device.mint(t, nonce))
	b := newAnchoredBackend(t, link, device)

	result, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.NoError(t, err)

	assert.True(t, result.(*Attestation).Anchored)
}

// softRootTcbInfo is the DiceTcbInfo a software root emits, as the bytes
// src/caps/alias.c writes: a SEQUENCE holding flags [7] with notSecure set
// (87 02 06 40). A literal on purpose, like the wire vectors.
var softRootTcbInfo = pkix.Extension{
	Id:    asn1.ObjectIdentifier{2, 23, 133, 5, 4, 1},
	Value: []byte{0x30, 0x04, 0x87, 0x02, 0x06, 0x40},
}

// softRootLink is a device whose CAPS names the software tier and which
// answers ATTEST_CERT with an alias certificate reporting notSecure.
func softRootLink(t *testing.T, device *aliasDevice, nonce []byte) *fakeLink {
	t.Helper()
	ext, err := dice.CreateUccsEvidenceExtension(aliasClaims(nonce))
	require.NoError(t, err)
	return newFakeLink().answer(tfw.CmdCaps, capsPayload(
		tfw.CryptoSoftware,
		tfw.FeatureAttest|tfw.FeatureAliasCert,
		tfw.AlgECDSAP256SHA256,
	)).answerAttestCert(device.sign(t, []pkix.Extension{ext, softRootTcbInfo}))
}

// Fleet policy is the relying party's, so the adapter decides nothing about a
// software root: with no permitted operational states configured, go-xkms
// refuses the notSecure the device truthfully reports.
func TestAttestKeyRefusesASoftRootByDefault(t *testing.T) {
	device := newAliasDevice(t)
	nonce := make([]byte, tfw.AliasNonceLen)
	nonce[0] = 0x51

	b := newTestBackend(t, softRootLink(t, device, nonce))

	_, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)

	assert.ErrorIs(t, err, dice.ErrOperationalStateNotPermitted)
}

// A caller that permits notSecure has decided to accept a software root, and
// the adapter passes that decision to go-xkms unchanged.
func TestAttestKeyVerifiesASoftRootTheCallerPermits(t *testing.T) {
	device := newAliasDevice(t)
	nonce := make([]byte, tfw.AliasNonceLen)
	nonce[0] = 0x52

	cfg := testConfig()
	cfg.Attestation = &AttestationConfig{PermittedFlags: dice.OperationalFlags{NotSecure: true}}
	b, err := NewBackend(context.Background(), cfg, newTestDevice(softRootLink(t, device, nonce)))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b.Close()) })

	result, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.NoError(t, err)

	att := result.(*Attestation)
	assert.Equal(t, nonce, att.Claims.Nonce)
	assert.Equal(t, tfw.CryptoSoftware, att.CryptoTier)
	assert.Equal(t, types.AttestLevelSoftware, att.AttestLevel)
}

// The alias chain leaves the adapter as the x5c of a device-attest-01 "dice"
// statement: the device's leaf, then the DeviceID certificate the operator
// configured, in the form go-xkms's own chain check reads (row
// device-onboarding). Leaf alone would leave a verifier that anchors in the
// DICE roots nothing to anchor with.
func TestAttestKeyHandsOverTheChainItVerified(t *testing.T) {
	device := newAliasDevice(t)
	nonce := make([]byte, tfw.AliasNonceLen)
	nonce[0] = 0x5C

	leaf := device.mint(t, nonce)
	link := secureElementLink().answerAttestCert(leaf)
	b := newAnchoredBackend(t, link, device)

	result, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.NoError(t, err)
	att := result.(*Attestation)

	require.Equal(t, [][]byte{leaf, device.deviceIDDER}, att.Chain,
		"leaf first, then the configured intermediates in their order")

	root, err := x509.ParseCertificate(device.rootDER)
	require.NoError(t, err)
	verifier, err := deviceattest01.NewTrustAnchorVerifier(deviceattest01.TrustAnchors{
		DICERoots: []*x509.Certificate{root},
	})
	require.NoError(t, err)
	require.NoError(t, verifier.VerifyAKCertificateChain(att.Chain),
		"go-xkms's x5c check anchors the chain as handed over")
	require.Error(t, verifier.VerifyAKCertificateChain([][]byte{att.Chain[0]}),
		"and the leaf alone does not reach the root, so the intermediate is what anchors it")
}

// Chain is the caller's to keep: editing it reaches neither the backend's
// configured intermediates nor the certificate bytes the device sent.
func TestChainDERCopiesEveryLink(t *testing.T) {
	device := newAliasDevice(t)
	leaf := device.mint(t, make([]byte, tfw.AliasNonceLen))
	leafCopy := bytes.Clone(leaf)
	rawCopy := bytes.Clone(device.deviceIDCert.Raw)

	chain := chainDER(leaf, []*x509.Certificate{device.deviceIDCert})
	require.Equal(t, [][]byte{leaf, device.deviceIDDER}, chain)

	chain[0][0] ^= 0xFF
	chain[1][0] ^= 0xFF
	assert.Equal(t, leafCopy, leaf, "the device's bytes are untouched")
	assert.Equal(t, rawCopy, device.deviceIDCert.Raw, "the configured intermediate is untouched")

	assert.Equal(t, [][]byte{leafCopy}, chainDER(leafCopy, nil), "no intermediates: the leaf alone")
}

// A certificate from a device the operator never enrolled is refused, not
// returned with Anchored false. Anchored false means no roots were configured;
// it never means anchoring ran and did not hold.
func TestAttestKeyRefusesACertificateFromAnUnknownIssuer(t *testing.T) {
	stranger := newAliasDevice(t)
	ours := newAliasDevice(t)
	nonce := make([]byte, tfw.AliasNonceLen)

	link := secureElementLink().answerAttestCert(stranger.mint(t, nonce))
	b := newAnchoredBackend(t, link, ours)

	_, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)

	assert.ErrorIs(t, err, dice.ErrChainVerificationFailed)
}

func TestInitAttestationRefusesATrustStoreItCannotLoad(t *testing.T) {
	cfg := testConfig()
	cfg.Attestation = &AttestationConfig{
		TrustStore: &truststore.Config{ExternalRootPaths: []string{
			filepath.Join(t.TempDir(), "there-is-no-such-file.pem"),
		}},
	}

	_, err := NewBackend(context.Background(), cfg, newTestDevice(secureElementLink()))

	assert.ErrorIs(t, err, ErrTrustStoreInit)
}

// failingRoots is a store whose reads fail as go-xkms's does once closed.
type failingRoots struct {
	poolErr  error
	countErr error
}

func (f failingRoots) CertPool() (*x509.CertPool, error) {
	if f.poolErr != nil {
		return nil, f.poolErr
	}
	return x509.NewCertPool(), nil
}

func (f failingRoots) Count() (int, error) { return 0, f.countErr }

// anchoringBackend is a Backend as initAttestation leaves it just before it
// reads the roots.
func anchoringBackend() *Backend {
	cfg := testConfig()
	cfg.Attestation = &AttestationConfig{TrustStore: &truststore.Config{}}
	return &Backend{config: cfg, logger: cfg.Logger}
}

func TestAnchorRootsRefusesAStoreThatCannotBeRead(t *testing.T) {
	closed := truststore.ErrStoreClosed
	for _, tc := range []struct {
		name      string
		store     failingRoots
		wantRoots bool
	}{
		{"cert pool fails", failingRoots{poolErr: closed}, false},
		{"count fails", failingRoots{countErr: closed}, true},
	} {
		t.Run(tc.name, func(t *testing.T) {
			b := anchoringBackend()

			err := b.anchorRoots(tc.store)

			require.ErrorIs(t, err, ErrTrustStoreInit)
			assert.ErrorIs(t, err, closed, "the store's own error stays reachable")
			assert.Equal(t, tc.wantRoots, b.roots != nil)
		})
	}
}

func TestAnchorRootsTakesThePoolTheStoreReturns(t *testing.T) {
	b := anchoringBackend()

	require.NoError(t, b.anchorRoots(failingRoots{}))

	assert.NotNil(t, b.roots)
}

func TestInitAttestationRefusesAnUnparseableIntermediate(t *testing.T) {
	cfg := testConfig()
	cfg.Attestation = &AttestationConfig{Intermediates: [][]byte{[]byte("not a certificate")}}

	_, err := NewBackend(context.Background(), cfg, newTestDevice(secureElementLink()))

	require.ErrorIs(t, err, ErrTrustStoreInit)
	assert.Contains(t, err.Error(), "intermediate 0")
}

// ------------------------------------------------------------- the device refuses

// AttestKey answers from the cached CAPS before it builds a frame, so it agrees
// with Capabilities().Attestation and costs no round trip. The two refusals
// stay distinct because CAPS already says which applies: no attestation
// command is a build to change, the command without an alias certificate is a
// part or tier to change.
func TestAttestKeyRefusesWhereCAPSSaysTheDeviceCannotAttest(t *testing.T) {
	tests := []struct {
		name    string
		caps    []byte
		want    error
		notWant error
	}{
		{"firmware without the command",
			capsPayload(tfw.CryptoSecureElement, tfw.FeatureAliasCert, tfw.AlgECDSAP256SHA256),
			ErrCommandUnavailable, ErrUnsupportedByDevice},
		{"software tier without the alias certificate",
			capsPayload(tfw.CryptoSoftware, tfw.FeatureAttest, tfw.AlgECDSAP256SHA256),
			ErrUnsupportedByDevice, ErrCommandUnavailable},
		{"no P-256 signer",
			capsPayload(tfw.CryptoSoftware, tfw.FeatureAttest|tfw.FeatureAliasCert, tfw.AlgHMACSHA256),
			ErrUnsupportedByDevice, ErrCommandUnavailable},
	}

	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			link := newFakeLink().answer(tfw.CmdCaps, tt.caps)
			b := newTestBackend(t, link)
			before := len(link.requests)

			_, err := b.AttestKey(context.Background(),
				&types.KeyAttributes{CN: DefaultKeyCN}, make([]byte, tfw.AliasNonceLen))

			require.ErrorIs(t, err, tt.want)
			assert.NotErrorIs(t, err, tt.notWant)
			assert.False(t, b.Capabilities().Attestation, "the gate and the flag agree")
			assert.Len(t, link.requests, before, "a refusal CAPS predicts costs no round trip")
		})
	}
}

// CAPS can be stale only across a reflash. A device whose CAPS says it can
// attest still goes to the wire, and its own refusal maps as it always has.
func TestAttestKeyMapsTheDeviceRefusalWhereCAPSSaysItCan(t *testing.T) {
	tests := []struct {
		name   string
		status tfw.Status
		want   error
	}{
		{"unsupported", tfw.StatusErrUnsupported, ErrUnsupportedByDevice},
		{"unknown command", tfw.StatusErrUnknownCmd, ErrCommandUnavailable},
	}

	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			link := secureElementLink().refuse(tfw.CmdAttestCert, tt.status)
			b := newTestBackend(t, link)
			require.True(t, b.Capabilities().Attestation)
			before := len(link.requests)

			_, err := b.AttestKey(context.Background(),
				&types.KeyAttributes{CN: DefaultKeyCN}, make([]byte, tfw.AliasNonceLen))

			require.ErrorIs(t, err, tt.want)
			assert.Greater(t, len(link.requests), before, "a full CAPS reaches the wire")
			assert.Equal(t, tfw.CmdAttestCert, link.requests[len(link.requests)-1].Cmd())
		})
	}
}

func TestAttestKeyReportsAnUnprovisionedDevice(t *testing.T) {
	link := secureElementLink().refuse(tfw.CmdAttestCert, tfw.StatusErrNotProvisioned)
	b := newTestBackend(t, link)

	_, err := b.AttestKey(context.Background(),
		&types.KeyAttributes{CN: DefaultKeyCN}, make([]byte, tfw.AliasNonceLen))

	assert.ErrorIs(t, err, ErrNotProvisioned)
}

// ------------------------------------------------------------------- guard rails

// A device with no crypto provider has no identity to attest to, so nothing is
// asked of it.
func TestAttestKeyRefusesWhenTheDeviceHasNoProvider(t *testing.T) {
	link := newFakeLink().answer(tfw.CmdCaps, capsPayload(tfw.CryptoNone, 0, 0))
	b := newTestBackend(t, link)
	before := len(link.requests)

	_, err := b.AttestKey(context.Background(),
		&types.KeyAttributes{CN: DefaultKeyCN}, make([]byte, tfw.AliasNonceLen))

	assert.ErrorIs(t, err, ErrNoDeviceKey)
	assert.Len(t, link.requests, before)
}

func TestCapabilitiesNowClaimAttestation(t *testing.T) {
	b := newTestBackend(t, secureElementLink())

	assert.True(t, b.Capabilities().Attestation)

	var _ types.AttestingKeyProvider = b
}

// ------------------------------------------------------------------- test device

// aliasDevice mints alias certificates the way the firmware does: a DeviceID
// key that signs, and a leaf carrying tcg-dice-UCCS-evidence, critical. The
// firmware's leaf also carries a non-critical DiceTcbInfo with flags and
// vendorInfo (#130, #48, the 504-byte vector); this helper leaves it out, because r23 section
// 6.1.4 lets UCCS stand in place of DiceTcbInfo and dice.Verify accepts
// either. Neither emits tcg-dice-Ueid: the ueid and the firmware measurement
// travel as CWT claims inside the evidence extension, since the certificate
// is assembled on an 8-bit part from a 249-byte template and every extra
// extension costs flash it does not have.
type aliasDevice struct {
	deviceID     *ecdsa.PrivateKey
	deviceIDCert *x509.Certificate
	deviceIDDER  []byte

	// The manufacturer root the DeviceID certificate descends from. Three
	// levels rather than two because that is the real shape: an operator
	// anchors on the manufacturer, and the DeviceID certificate in between is
	// supplied by configuration since the device has nowhere to keep it.
	rootDER []byte
}

func newAliasDevice(t *testing.T) *aliasDevice {
	t.Helper()

	rootKey, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	require.NoError(t, err)
	rootTmpl := &x509.Certificate{
		SerialNumber:          big.NewInt(1),
		Subject:               pkix.Name{CommonName: "tfw Manufacturer Root"},
		NotBefore:             time.Now().Add(-time.Hour),
		NotAfter:              time.Now().Add(24 * time.Hour),
		IsCA:                  true,
		BasicConstraintsValid: true,
		KeyUsage:              x509.KeyUsageCertSign,
	}
	rootDER, err := x509.CreateCertificate(rand.Reader, rootTmpl, rootTmpl, &rootKey.PublicKey, rootKey)
	require.NoError(t, err)
	root, err := x509.ParseCertificate(rootDER)
	require.NoError(t, err)

	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	require.NoError(t, err)
	tmpl := &x509.Certificate{
		SerialNumber:          big.NewInt(2),
		Subject:               pkix.Name{CommonName: "tfw DeviceID"},
		NotBefore:             time.Now().Add(-time.Hour),
		NotAfter:              time.Now().Add(24 * time.Hour),
		IsCA:                  true,
		BasicConstraintsValid: true,
		KeyUsage:              x509.KeyUsageCertSign,
	}
	der, err := x509.CreateCertificate(rand.Reader, tmpl, root, &key.PublicKey, rootKey)
	require.NoError(t, err)
	cert, err := x509.ParseCertificate(der)
	require.NoError(t, err)

	return &aliasDevice{deviceID: key, deviceIDCert: cert, deviceIDDER: der, rootDER: rootDER}
}

// mint produces an alias certificate carrying the challenge.
func (d *aliasDevice) mint(t *testing.T, nonce []byte) []byte {
	t.Helper()
	ext, err := dice.CreateUccsEvidenceExtension(aliasClaims(nonce))
	require.NoError(t, err)
	return d.sign(t, []pkix.Extension{ext})
}

// mintWithout produces one with no evidence extension at all.
func (d *aliasDevice) mintWithout(t *testing.T) []byte {
	t.Helper()
	return d.sign(t, nil)
}

// mintSignedWith produces an alias certificate signed with an algorithm other
// than the ECDSA-SHA256 the element performs. The DeviceID key still signs it,
// so this is the certificate a host would see if the signing side ever changed
// algorithm -- not a forgery from elsewhere.
func (d *aliasDevice) mintSignedWith(t *testing.T, nonce []byte, alg x509.SignatureAlgorithm) []byte {
	t.Helper()
	ext, err := dice.CreateUccsEvidenceExtension(aliasClaims(nonce))
	require.NoError(t, err)

	alias, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	require.NoError(t, err)

	tmpl := &x509.Certificate{
		SerialNumber:       big.NewInt(3),
		Subject:            pkix.Name{CommonName: "tfw Alias"},
		NotBefore:          time.Now().Add(-time.Hour),
		NotAfter:           time.Now().Add(24 * time.Hour),
		ExtraExtensions:    []pkix.Extension{ext},
		SignatureAlgorithm: alg,
	}
	der, err := x509.CreateCertificate(rand.Reader, tmpl, d.deviceIDCert, &alias.PublicKey, d.deviceID)
	require.NoError(t, err)
	return der
}

// mintOnCurve produces one whose subject key is on some other curve, which the
// element could not have generated.
func (d *aliasDevice) mintOnCurve(t *testing.T, nonce []byte, curve elliptic.Curve) []byte {
	t.Helper()
	ext, err := dice.CreateUccsEvidenceExtension(aliasClaims(nonce))
	require.NoError(t, err)
	return d.signOn(t, []pkix.Extension{ext}, curve)
}

func (d *aliasDevice) sign(t *testing.T, extensions []pkix.Extension) []byte {
	t.Helper()
	return d.signOn(t, extensions, elliptic.P256())
}

func (d *aliasDevice) signOn(t *testing.T, extensions []pkix.Extension, curve elliptic.Curve) []byte {
	t.Helper()
	alias, err := ecdsa.GenerateKey(curve, rand.Reader)
	require.NoError(t, err)

	tmpl := &x509.Certificate{
		SerialNumber:    big.NewInt(3),
		Subject:         pkix.Name{CommonName: "tfw Alias"},
		NotBefore:       time.Now().Add(-time.Hour),
		NotAfter:        time.Now().Add(24 * time.Hour),
		ExtraExtensions: extensions,
	}
	der, err := x509.CreateCertificate(rand.Reader, tmpl, d.deviceIDCert, &alias.PublicKey, d.deviceID)
	require.NoError(t, err)
	return der
}

// newAnchoredBackend attaches a backend anchored on this device's manufacturer
// root, with the DeviceID certificate supplied as an intermediate.
//
// The root goes to a file because that is the configuration path an operator
// uses. t.TempDir removes it, so the checkout is as clean after the test as
// before -- a run that left a file behind would fail CI on a dirty tree.
func newAnchoredBackend(t *testing.T, link *fakeLink, device *aliasDevice) *Backend {
	t.Helper()
	path := filepath.Join(t.TempDir(), "manufacturer-root.pem")
	require.NoError(t, os.WriteFile(path,
		pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: device.rootDER}), 0o600))

	cfg := testConfig()
	cfg.Attestation = &AttestationConfig{
		TrustStore:    &truststore.Config{ExternalRootPaths: []string{path}},
		Intermediates: [][]byte{device.deviceIDDER},
	}

	b, err := NewBackend(context.Background(), cfg, newTestDevice(link))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b.Close()) })
	return b
}

// The residency check runs on the path a device actually takes, not only when
// called directly: a certificate that is well formed, correctly anchored and on
// the wrong curve must still be refused.
func TestAttestKeyRefusesANonP256CertificateEndToEnd(t *testing.T) {
	device := newAliasDevice(t)
	nonce := make([]byte, tfw.AliasNonceLen)

	// Signed by the P-256 DeviceID key, so the signature algorithm is the one
	// the element makes and only the SUBJECT key is wrong. Otherwise the
	// signature check fires first and the curve check is never reached.
	link := secureElementLink().answerAttestCert(device.mintOnCurve(t, nonce, elliptic.P384()))
	b := newTestBackend(t, link)

	_, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)

	require.ErrorIs(t, err, dice.ErrUnsupportedKeyType)
	assert.Contains(t, err.Error(), "P-384")
}

// Intermediates are parsed once at construction rather than per attestation. A
// backend that deferred it would discover a bad configuration in front of a
// device waiting to enrol.
func TestInitAttestationLoadsIntermediatesWithoutATrustStore(t *testing.T) {
	device := newAliasDevice(t)
	cfg := testConfig()
	cfg.Attestation = &AttestationConfig{Intermediates: [][]byte{device.deviceIDDER}}

	b, err := NewBackend(context.Background(), cfg, newTestDevice(secureElementLink()))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b.Close()) })
	require.Len(t, b.intermediateCerts, 1, "the intermediate is parsed at construction")
	assert.Equal(t, device.deviceIDDER, b.intermediateCerts[0].Raw)

	// No roots, so nothing anchors -- and Anchored says so rather than the
	// intermediates standing in for an anchor.
	nonce := make([]byte, tfw.AliasNonceLen)
	link := secureElementLink().answerAttestCert(device.mint(t, nonce))
	b2, err := NewBackend(context.Background(), cfg, newTestDevice(link))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b2.Close()) })

	result, err := b2.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.NoError(t, err)
	assert.False(t, result.(*Attestation).Anchored)
}

// The disagreement this used to pin is closed. dice.Verify demanded a
// DiceTcbInfo extension that the AVR alias profile does not carry, so the
// backend open-coded the checks instead; r23 section 6.1.4 says UCCS "MAY be
// used in addition to or in place of DiceTcbInfoSeq or DiceTcbInfo", so the
// verifier was wrong rather than the device. This asserts the fix, because a
// regression there would silently send the backend back to a long way round
// that no longer exists.
func TestDiceVerifyAcceptsTheProfileTheDeviceEmits(t *testing.T) {
	der, err := hex.DecodeString(vecAliasCertHex)
	require.NoError(t, err)
	nonce, err := hex.DecodeString(vecAliasCertNonceHex)
	require.NoError(t, err)
	leaf, err := x509.ParseCertificate(der)
	require.NoError(t, err)

	// No TrustedRoots: this asserts the EVIDENCE contract, not anchoring. The
	// certificate is self-signed by the device's own DeviceID key, which is
	// what the AVR profile produces.
	evidence, err := dice.Verify([]*x509.Certificate{leaf}, &dice.VerifyOptions{
		ExpectedNonce: nonce,
	})
	require.NoError(t, err, "the device's leaf is conforming and must verify")
	require.NotNil(t, evidence)
	// The leaf carries DiceTcbInfo (#130): the element root sets no flag bit,
	// and since #48 vendorInfo states the hardware root type.
	require.NotNil(t, evidence.TcbInfo, "the AVR profile carries DiceTcbInfo")
	assert.NotNil(t, evidence.TcbInfo.Flags, "the root is stated in flags")
	hw, err := dice.RootTypeVendorInfo(dice.RootTypeHardware)
	require.NoError(t, err)
	assert.Equal(t, hw, evidence.TcbInfo.VendorInfo, "vendorInfo is the hardware root type")
	require.NotNil(t, evidence.Claims)
	assert.Equal(t, nonce, evidence.Claims.Nonce)
}

// TestAttestKeyRefusesAnAliasThatIsNotECDSASHA256Signed covers what this
// backend promises about the certificates it accepts.
//
// The signature algorithm belongs to the ISSUER, so dice.Verify checks it on
// certificates a device-resident key signed -- and in both chain shapes this
// backend ever sees there is no such certificate to check it on. The ordinary
// chain is the alias leaf alone; the anchored chain adds a DeviceID
// certificate that carries no DICE extension of its own and is therefore not
// classified as device-resident. Without the profile saying that the leaf's
// issuer IS the element, an alias signed with ECDSA-SHA384 verified against a
// backend whose documentation promises the one algorithm the part emits.
func TestAttestKeyRefusesAnAliasThatIsNotECDSASHA256Signed(t *testing.T) {
	device := newAliasDevice(t)
	nonce := bytes.Repeat([]byte{0x31}, tfw.AliasNonceLen)
	der := device.mintSignedWith(t, nonce, x509.ECDSAWithSHA384)

	// Both shapes, because each reaches dice.Verify with a different chain and
	// neither of them carries a device-resident issuer.
	t.Run("unanchored", func(t *testing.T) {
		b := newTestBackend(t, secureElementLink().answerAttestCert(der))
		_, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
		require.Error(t, err, "an alias signed with ECDSA-SHA384 was accepted")
		assert.ErrorIs(t, err, dice.ErrUnsupportedSignatureAlgorithm)
	})

	t.Run("anchored", func(t *testing.T) {
		require.False(t, dice.HasExtensions(device.deviceIDCert),
			"the DeviceID certificate must carry no DICE evidence, or it is checked for another reason")

		b := newAnchoredBackend(t, secureElementLink().answerAttestCert(der), device)
		_, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
		require.Error(t, err, "an alias signed with ECDSA-SHA384 was accepted")
		assert.ErrorIs(t, err, dice.ErrUnsupportedSignatureAlgorithm)
	})

	// And the algorithm the element does emit still passes, so what is refused
	// is a signature and not the profile.
	b := newTestBackend(t, secureElementLink().answerAttestCert(device.mint(t, nonce)))
	_, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.NoError(t, err)
}

// pinnedBackend is a backend whose only anchor is the provisioned DeviceID
// key pin, the raw-key path: no trust store, no intermediates.
func pinnedBackend(t *testing.T, link *fakeLink, pin *ecdsa.PublicKey) *Backend {
	t.Helper()
	spki, err := x509.MarshalPKIXPublicKey(pin)
	require.NoError(t, err)
	cfg := testConfig()
	cfg.Attestation = &AttestationConfig{DeviceIDKey: spki}
	b, err := NewBackend(context.Background(), cfg, newTestDevice(link))
	require.NoError(t, err)
	t.Cleanup(func() { require.NoError(t, b.Close()) })
	return b
}

// mintOverDeviceID is the raw-key profile's alias certificate: its subject key
// is the DeviceID key itself, and the DeviceID key signs it.
func (d *aliasDevice) mintOverDeviceID(t *testing.T, nonce []byte) []byte {
	t.Helper()
	return d.mintCarrying(t, nonce, &d.deviceID.PublicKey)
}

// mintCarrying is an alias certificate this device's DeviceID key signs over
// subject, whatever key that is.
func (d *aliasDevice) mintCarrying(t *testing.T, nonce []byte, subject *ecdsa.PublicKey) []byte {
	t.Helper()
	ext, err := dice.CreateUccsEvidenceExtension(aliasClaims(nonce))
	require.NoError(t, err)
	tmpl := &x509.Certificate{
		SerialNumber:    big.NewInt(4),
		Subject:         pkix.Name{CommonName: "tfw Alias"},
		NotBefore:       time.Now().Add(-time.Hour),
		NotAfter:        time.Now().Add(24 * time.Hour),
		ExtraExtensions: []pkix.Extension{ext},
	}
	der, err := x509.CreateCertificate(rand.Reader, tmpl, d.deviceIDCert, subject, d.deviceID)
	require.NoError(t, err)
	return der
}

// A leaf the pinned DeviceID key signed correctly, but over some other subject
// key, is not the device's: go-xkms's raw-key verifier refuses it
// (ErrAttestedKeyMismatch), so the adapter must not report it anchored.
func TestAttestKeyRefusesASignedAliasCarryingAnotherKey(t *testing.T) {
	device := newAliasDevice(t)
	nonce := bytes.Repeat([]byte{0x32}, tfw.AliasNonceLen)
	der := device.mint(t, nonce)

	leaf, err := x509.ParseCertificate(der)
	require.NoError(t, err)
	require.NoError(t, leaf.CheckSignatureFrom(device.deviceIDCert),
		"the alias must be signed by the pinned key, or the signature check refuses it instead")

	b := pinnedBackend(t, secureElementLink().answerAttestCert(der), &device.deviceID.PublicKey)
	att, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.ErrorIs(t, err, ErrDeviceIDKeyMismatch)
	assert.Nil(t, att)
}

// The leaf that carries the pinned key and is signed by it is anchored.
func TestAttestKeyAnchorsAnAliasCarryingThePinnedKey(t *testing.T) {
	device := newAliasDevice(t)
	nonce := bytes.Repeat([]byte{0x33}, tfw.AliasNonceLen)

	b := pinnedBackend(t, secureElementLink().answerAttestCert(device.mintOverDeviceID(t, nonce)), &device.deviceID.PublicKey)
	result, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.NoError(t, err)
	assert.True(t, result.(*Attestation).Anchored)
	assert.Equal(t, testMeasurement, result.(*Attestation).ApplicationEvidence[:])
}

// A leaf that carries the pinned key and is signed by it, but whose claim 273
// CoSWID omits its producer fields and orders its file keys wrongly, is
// refused: go-xkms's enrolment verifier refuses that claim even when its hash
// matches the registered reference, so the adapter never reports it anchored.
func TestAttestKeyRefusesAPinnedAliasWithAMalformedCoSWID(t *testing.T) {
	device := newAliasDevice(t)
	nonce := bytes.Repeat([]byte{0x35}, tfw.AliasNonceLen)
	ext, err := dice.CreateUccsEvidenceExtension(&dice.ClaimsSet{
		Nonce: nonce,
		Other: map[int64][]byte{273: producerlessMeasurementClaim("app", testMeasurement)},
	})
	require.NoError(t, err)
	tmpl := &x509.Certificate{
		SerialNumber:    big.NewInt(5),
		Subject:         pkix.Name{CommonName: "tfw Alias"},
		NotBefore:       time.Now().Add(-time.Hour),
		NotAfter:        time.Now().Add(24 * time.Hour),
		ExtraExtensions: []pkix.Extension{ext},
	}
	der, err := x509.CreateCertificate(rand.Reader, tmpl, device.deviceIDCert, &device.deviceID.PublicKey, device.deviceID)
	require.NoError(t, err)

	b := pinnedBackend(t, secureElementLink().answerAttestCert(der), &device.deviceID.PublicKey)
	att, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.ErrorIs(t, err, dice.ErrMeasurementsShape)
	assert.Nil(t, att)
}

// A leaf carrying the pinned key but signed by another key is refused by the
// signature check (LeafSignerKey), never anchored.
func TestAttestKeyRefusesAnAliasCarryingThePinButSignedByAnother(t *testing.T) {
	device := newAliasDevice(t)
	other := newAliasDevice(t)
	nonce := bytes.Repeat([]byte{0x34}, tfw.AliasNonceLen)
	// The leaf carries the pinned key, so the subject comparison passes and
	// only the signature check can refuse it: other's DeviceID key signs it.
	der := other.mintCarrying(t, nonce, &device.deviceID.PublicKey)
	leaf, err := x509.ParseCertificate(der)
	require.NoError(t, err)
	require.True(t, leaf.PublicKey.(*ecdsa.PublicKey).Equal(&device.deviceID.PublicKey),
		"the leaf must carry the pin, or the subject comparison refuses it instead")

	b := pinnedBackend(t, secureElementLink().answerAttestCert(der), &device.deviceID.PublicKey)
	att, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.ErrorIs(t, err, dice.ErrChainVerificationFailed)
	assert.NotErrorIs(t, err, ErrDeviceIDKeyMismatch)
	assert.Nil(t, att)
}

// nil DeviceIDKey is no pin; a non-nil empty one is a pin that lost its bytes
// and is refused when the backend is built, never read as omitted.
func TestInitAttestationRefusesAnEmptyDeviceIDKey(t *testing.T) {
	cfg := testConfig()
	cfg.Attestation = &AttestationConfig{DeviceIDKey: []byte{}}
	_, err := NewBackend(context.Background(), cfg, newTestDevice(secureElementLink()))
	require.ErrorIs(t, err, ErrTrustStoreInit)
	// The refusal renders: an error with no cause must not panic in Error.
	require.NotPanics(t, func() { _ = err.Error() })
	assert.Equal(t, ErrTrustStoreInit.Error()+": device id key is empty", err.Error())

	cfg = testConfig()
	cfg.Attestation = &AttestationConfig{DeviceIDKey: nil}
	b, err := NewBackend(context.Background(), cfg, newTestDevice(secureElementLink()))
	require.NoError(t, err)
	require.NoError(t, b.Close())
}

// The pin is P-256 or nothing, as go-xkms holds a provisioning record to: a
// key on any other curve is refused when the backend is built.
func TestInitAttestationRefusesANonP256DeviceIDKey(t *testing.T) {
	want := ErrTrustStoreInit.Error() + ": device id key is not an ECDSA P-256 key"
	refuse := func(t *testing.T, spki []byte) {
		t.Helper()
		cfg := testConfig()
		cfg.Attestation = &AttestationConfig{DeviceIDKey: spki}
		_, err := NewBackend(context.Background(), cfg, newTestDevice(secureElementLink()))
		require.ErrorIs(t, err, ErrTrustStoreInit)
		// The refusal renders: an error with no cause must not panic in Error.
		require.NotPanics(t, func() { _ = err.Error() })
		assert.Equal(t, want, err.Error())
	}
	for _, curve := range []elliptic.Curve{elliptic.P224(), elliptic.P384(), elliptic.P521()} {
		t.Run(curve.Params().Name, func(t *testing.T) {
			key, err := ecdsa.GenerateKey(curve, rand.Reader)
			require.NoError(t, err)
			spki, err := x509.MarshalPKIXPublicKey(&key.PublicKey)
			require.NoError(t, err)
			refuse(t, spki)
		})
	}
	t.Run("Ed25519", func(t *testing.T) {
		pub, _, err := ed25519.GenerateKey(rand.Reader)
		require.NoError(t, err)
		spki, err := x509.MarshalPKIXPublicKey(pub)
		require.NoError(t, err)
		refuse(t, spki)
	})
}

// testMeasurement is the application evidence the synthetic alias
// certificates carry in claim 273.
var testMeasurement = bytes.Repeat([]byte{0xA5}, tfw.ApplicationEvidenceLen)

// aliasClaims is the claims set a device states: the nonce, and claim 273 in
// the one-file shape src/caps/uccs.c emits.
func aliasClaims(nonce []byte) *dice.ClaimsSet {
	return &dice.ClaimsSet{
		Nonce: nonce,
		Other: map[int64][]byte{273: measurementClaim("app", testMeasurement)},
	}
}

// cborHead is a CBOR item head for a length or value under 65536.
func cborHead(major byte, n int) []byte {
	switch {
	case n < 24:
		return []byte{major | byte(n)}
	case n < 256:
		return []byte{major | 24, byte(n)}
	default:
		return []byte{major | 25, byte(n >> 8), byte(n)}
	}
}

// claim273 wraps a CoSWID as claim 273: [[258, bstr .cbor coswid]].
func claim273(coswid []byte) []byte {
	claim := []byte{0x81, 0x82, 0x19, 0x01, 0x02} // [[258,
	claim = append(claim, cborHead(0x40, len(coswid))...)
	return append(claim, coswid...) // bstr]]
}

// measurementClaim encodes claim 273 as src/caps/uccs.c does: a CoSWID carrying
// tag-id, software-name, entity {entity-name, role tag-creator}, evidence
// {file {hash [1, hash], fs-name name}} and tag-version 0, every map's keys in
// canonical order. Hand-encoded so the test does not borrow the decoder it
// checks.
func measurementClaim(name string, hash []byte) []byte {
	tstr := func(s string) []byte { return append(cborHead(0x60, len(s)), s...) }
	var file []byte
	file = append(file, 0xA2, 0x07, 0x82, 0x01) // map(2), key 7 (hash): [1 (sha-256),
	file = append(file, cborHead(0x40, len(hash))...)
	file = append(file, hash...)    // hash-value]
	file = append(file, 0x18, 0x18) // key 24 (fs-name)
	file = append(file, tstr(name)...)

	tagID := bytes.Repeat([]byte{0xBC}, 16)
	var coswid []byte
	coswid = append(coswid, 0xA5)             // map(5)
	coswid = append(coswid, 0x00, 0x50)       // 0 (tag-id): bstr(16)
	coswid = append(coswid, tagID...)         //
	coswid = append(coswid, 0x01)             // 1 (software-name)
	coswid = append(coswid, tstr("tfw")...)   //
	coswid = append(coswid, 0x02, 0xA2)       // 2 (entity): map(2)
	coswid = append(coswid, 0x18, 0x1F)       //   31 (entity-name)
	coswid = append(coswid, tstr("tfw")...)   //
	coswid = append(coswid, 0x18, 0x21, 0x01) //   33 (role): 1 (tag-creator)
	coswid = append(coswid, 0x03, 0xA1, 0x11) // 3 (evidence): {17 (file):
	coswid = append(coswid, file...)          //   file}
	coswid = append(coswid, 0x0C, 0x00)       // 12 (tag-version): 0
	return claim273(coswid)
}

// producerlessMeasurementClaim is claim 273 with a CoSWID that omits the
// producer fields (tag-id, software-name, entity, tag-version) and encodes its
// file keys out of order (24 before 7): the hash is still where a lenient
// reader finds it, but go-xkms's enrolment verifier refuses the claim.
func producerlessMeasurementClaim(name string, hash []byte) []byte {
	var file []byte
	file = append(file, 0xA2, 0x18, 0x18) // map(2), key 24 (fs-name)
	file = append(file, cborHead(0x60, len(name))...)
	file = append(file, name...)
	file = append(file, 0x07, 0x82, 0x01) // key 7 (hash), [1 (sha-256),
	file = append(file, cborHead(0x40, len(hash))...)
	file = append(file, hash...)                                     // hash-value]
	return claim273(append([]byte{0xA1, 0x03, 0xA1, 0x11}, file...)) // {3: {17: file}}
}

func TestAttestKeyReportsTheMeasurementSdkGoDecodes(t *testing.T) {
	device := newAliasDevice(t)
	nonce := bytes.Repeat([]byte{0x24}, tfw.AliasNonceLen)

	b := newTestBackend(t, secureElementLink().answerAttestCert(device.mint(t, nonce)))
	result, err := b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)
	require.NoError(t, err)

	att, ok := result.(*Attestation)
	require.True(t, ok)
	assert.Equal(t, testMeasurement, att.ApplicationEvidence[:])
}

// TestAttestKeyRefusesAMeasurementTheEnrolmentServerRefuses: a chain
// dice.Verify accepts is still refused when claim 273 is not the shape go-xkms's
// enrolment server reads (dice.ApplicationEvidence).
func TestAttestKeyRefusesAMeasurementTheEnrolmentServerRefuses(t *testing.T) {
	cases := []struct {
		name  string
		other map[int64][]byte
	}{
		{"no claim 273", nil},
		{"a 31-byte hash", map[int64][]byte{273: measurementClaim("app", testMeasurement[:31])}},
		{"a file that is not app", map[int64][]byte{273: measurementClaim("bin", testMeasurement)}},
		{"claim 273 that is not an array", map[int64][]byte{273: {0x01}}},
		{"a CoSWID without its producer fields", map[int64][]byte{273: producerlessMeasurementClaim("app", testMeasurement)}},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			device := newAliasDevice(t)
			nonce := bytes.Repeat([]byte{0x42}, tfw.AliasNonceLen)
			ext, err := dice.CreateUccsEvidenceExtension(&dice.ClaimsSet{Nonce: nonce, Other: tc.other})
			require.NoError(t, err)

			b := newTestBackend(t, secureElementLink().answerAttestCert(device.sign(t, []pkix.Extension{ext})))
			_, err = b.AttestKey(context.Background(), &types.KeyAttributes{CN: DefaultKeyCN}, nonce)

			assert.ErrorIs(t, err, ErrMalformedCertificate)
			assert.ErrorIs(t, err, dice.ErrMeasurementsShape, "the refusal is the enrolment server's decoder's")
		})
	}
}
