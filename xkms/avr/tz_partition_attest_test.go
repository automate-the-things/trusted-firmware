//go:build tfwsim

// Copyright (c) 2026 Jeremy Hahn
// Copyright (c) 2026 Automate The Things, LLC
//
// This file is part of trusted-firmware.

package avr

// #608 slice 6: device-attest-01 against the evidence the TF-M partition path
// emits. test_dice_client_psa --emit-alias-cert drives the non-secure client
// through the partition, the DICE core and the soft provider (slice 5's fake
// psa_call), and writes the alias certificate and the DeviceID public key
// that came back over the wire. go-xkms, at the version xkms/go.mod pins,
// must accept that evidence and refuse it for another challenge, another
// UEID and a changed alias certificate.
//
// Slice 9g adds the finalize half: the emitter also writes the signature
// ATTEST_CSR returned for the same nonce, which the alias key made. go-xkms
// must accept that request for the certificate the partition answered, and
// refuse it for another nonce and for another certificate.
//
// The partition path is two-tier: the alias certificate carries the alias
// key and is signed by the DeviceID key. That is go-xkms's endorsement path
// (ProvisionedDevice.DeviceIDCertificate): the registry holds the DeviceID
// certificate a provisioning CA issued for the DeviceID key, anchored in the
// DICE roots and naming the device's UEID. The device never serves that
// certificate; the test plays the provisioning CA and issues it for the key
// the partition returned.

import (
	"bytes"
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/asn1"
	"encoding/hex"
	"math/big"
	"os"
	"os/exec"
	"path/filepath"
	"testing"
	"time"

	deviceattest01 "github.com/jeremyhahn/go-xkms/pkg/acme/challenges/device-attest-01"
	"github.com/jeremyhahn/go-xkms/pkg/attestation/dice"
	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

// tzUeidHex is the UEID go-xkms reads from the partition's alias certificate:
// the RAND type byte, then the emitter's 16-byte attest id (01, 11..1f).
const tzUeidHex = "01" + "01111213141516171819" + "1a1b1c1d1e1f"

// tzEvidence is what the partition path returned for one challenge.
type tzEvidence struct {
	cert  []byte            // alias certificate DER
	alias *x509.Certificate // the same, parsed
	key   *ecdsa.PublicKey  // DeviceID public key
	csr   []byte            // ATTEST_CSR's r||s for the same nonce
}

func emitTZEvidence(t *testing.T, keyAuth string) tzEvidence {
	t.Helper()
	return emitTZEvidenceAt(t, keyAuth)
}

// emitTZEvidenceAt is emitTZEvidence with the emitter's optional last
// argument: the byte, in hex, that fills the partition's CDI. Another CDI is
// another alias key under the same DeviceID key.
func emitTZEvidenceAt(t *testing.T, keyAuth string, cdi ...string) tzEvidence {
	t.Helper()
	dir := os.Getenv("TFWSIM_DIR")
	require.NotEmpty(t, dir, "TFWSIM_DIR names the host build (make xkms-test sets it)")
	bin := filepath.Join(dir, "test_dice_client_psa")

	nonce := deviceattest01.DICENonce(keyAuth)
	out := t.TempDir()
	certPath := filepath.Join(out, "alias.der")
	pubPath := filepath.Join(out, "deviceid.pub")
	csrPath := filepath.Join(out, "csr.sig")
	args := append([]string{"--emit-alias-cert", hex.EncodeToString(nonce[:]), certPath, pubPath, csrPath}, cdi...)
	cmd := exec.Command(bin, args...)
	msg, err := cmd.CombinedOutput()
	require.NoError(t, err, "emitter: %s", msg)

	cert, err := os.ReadFile(certPath)
	require.NoError(t, err)
	pub, err := os.ReadFile(pubPath)
	require.NoError(t, err)
	require.Len(t, pub, 64, "the DeviceID key is X||Y on P-256")
	csr, err := os.ReadFile(csrPath)
	require.NoError(t, err)
	require.Len(t, csr, tfw.CSRSigLen, "ATTEST_CSR answers r||s")
	alias, err := x509.ParseCertificate(cert)
	require.NoError(t, err)

	key := &ecdsa.PublicKey{
		Curve: elliptic.P256(),
		X:     new(big.Int).SetBytes(pub[:32]),
		Y:     new(big.Int).SetBytes(pub[32:]),
	}
	return tzEvidence{cert: cert, alias: alias, key: key, csr: csr}
}

// possessionRequest is the certification request a host assembles from the
// partition's answer: go-xkms's request for the alias certificate's key and
// claims and keyAuth's nonce, with the signature ATTEST_CSR returned.
func (ev tzEvidence) possessionRequest(t *testing.T, keyAuth string) *x509.CertificateRequest {
	t.Helper()
	claims, err := dice.UccsFromCertificate(ev.alias)
	require.NoError(t, err)
	alias, ok := ev.alias.PublicKey.(*ecdsa.PublicKey)
	require.True(t, ok, "the alias key is an ECDSA key")
	cri, err := deviceattest01.BuildPossessionCRI(alias, claims, deviceattest01.DICENonce(keyAuth))
	require.NoError(t, err)
	sig, err := asn1.Marshal(struct{ R, S *big.Int }{
		new(big.Int).SetBytes(ev.csr[:tfw.CSRSigLen/2]),
		new(big.Int).SetBytes(ev.csr[tfw.CSRSigLen/2:]),
	})
	require.NoError(t, err)
	der, err := deviceattest01.AssemblePossessionCSR(cri, sig)
	require.NoError(t, err)
	return parseCSR(t, der)
}

// applicationReference is the application evidence of ev's alias certificate,
// which the test's registry records as the device's reference.
func (ev tzEvidence) applicationReference(t *testing.T) []byte {
	t.Helper()
	claims, err := dice.UccsFromCertificate(ev.alias)
	require.NoError(t, err)
	reference, err := dice.ApplicationEvidence(claims.Other[dice.ClaimMeasurements])
	require.NoError(t, err)
	return reference
}

// verifyTZEvidence is ev as go-xkms holds it after the challenge.
func verifyTZEvidence(t *testing.T, ev tzEvidence) *deviceattest01.VerifiedAttestation {
	t.Helper()
	verifier := tzVerifier(t, provisionTZDevice(t, ev, tzUeidHex), tzUeidHex)
	verified, err := deviceattest01.VerifyAttestation(context.Background(), verifier, tzRequest(t, ev.cert), recKeyAuth)
	require.NoError(t, err)
	return verified
}

// tzProvisioning is the provisioning CA's side: its root, and the DeviceID
// certificate it issued for the partition's DeviceID key.
type tzProvisioning struct {
	root     *x509.Certificate
	deviceID []byte
}

// provisionTZDevice issues the DeviceID certificate for ev's DeviceID key,
// naming ueidHex in a tcg-dice-Ueid extension. Its subject and key identifier
// are the alias certificate's issuer and authority key identifier, which is
// the DeviceID certificate's name the partition signs under.
func provisionTZDevice(t *testing.T, ev tzEvidence, ueidHex string) tzProvisioning {
	t.Helper()
	rootKey, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	require.NoError(t, err)
	rootTmpl := &x509.Certificate{
		SerialNumber:          big.NewInt(1),
		Subject:               pkix.Name{CommonName: "tfw Provisioning Root"},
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

	ueid, err := hex.DecodeString(ueidHex)
	require.NoError(t, err)
	ueidExt, err := dice.CreateUeidExtension(ueid)
	require.NoError(t, err)
	tmpl := &x509.Certificate{
		SerialNumber:          big.NewInt(2),
		RawSubject:            ev.alias.RawIssuer,
		SubjectKeyId:          ev.alias.AuthorityKeyId,
		NotBefore:             time.Now().Add(-time.Hour),
		NotAfter:              time.Now().Add(24 * time.Hour),
		IsCA:                  true,
		BasicConstraintsValid: true,
		KeyUsage:              x509.KeyUsageCertSign,
		ExtraExtensions:       []pkix.Extension{ueidExt},
	}
	der, err := x509.CreateCertificate(rand.Reader, tmpl, root, ev.key, rootKey)
	require.NoError(t, err)
	return tzProvisioning{root: root, deviceID: der}
}

// tzSoftTierPolicy is the DICE policy a verifier states for the host path:
// the soft provider reports a software-only tier, so its alias certificate
// says notSecure, and only a verifier that permits that state accepts it.
var tzSoftTierPolicy = deviceattest01.DICEPolicy{
	RequireDeviceSignedLeaf: true,
	PermittedFlags:          dice.OperationalFlags{NotSecure: true},
}

// tzVerifier is go-xkms's verifier anchored in the provisioning root, with
// the DeviceID certificate recorded under recordUeid, on the soft-tier policy.
func tzVerifier(t *testing.T, p tzProvisioning, recordUeid string) *deviceattest01.TrustAnchorVerifier {
	t.Helper()
	return tzVerifierWith(t, p, recordUeid, tzSoftTierPolicy)
}

func tzVerifierWith(t *testing.T, p tzProvisioning, recordUeid string, policy deviceattest01.DICEPolicy) *deviceattest01.TrustAnchorVerifier {
	t.Helper()
	verifier, err := deviceattest01.NewTrustAnchorVerifier(deviceattest01.TrustAnchors{
		DICERoots: []*x509.Certificate{p.root},
		Devices:   deviceRegistry{recordUeid: {DeviceIDCertificate: p.deviceID}},
		DICE:      policy,
	})
	require.NoError(t, err)
	return verifier
}

func tzRequest(t *testing.T, der []byte) []byte {
	t.Helper()
	payload, err := deviceattest01.EncodeAttestationRequest(&deviceattest01.AttestationObject{
		Format:       deviceattest01.FormatDICE.String(),
		AttStatement: deviceattest01.AttestationStatement{X5c: []interface{}{der}},
	})
	require.NoError(t, err)
	return payload
}

func TestTZPartitionEvidenceIsAccepted(t *testing.T) {
	ev := emitTZEvidence(t, recKeyAuth)
	identity, err := deviceattest01.DeviceIdentityFromCertificate(deviceattest01.FormatDICE, ev.alias)
	require.NoError(t, err)
	assert.Equal(t, tzUeidHex, identity, "the identity is the partition's ueid, type byte included")

	p := provisionTZDevice(t, ev, tzUeidHex)
	verifier := tzVerifier(t, p, tzUeidHex)
	verified, err := deviceattest01.VerifyAttestation(context.Background(), verifier, tzRequest(t, ev.cert), recKeyAuth)
	require.NoError(t, err)

	served, err := verified.DeviceIdentity()
	require.NoError(t, err)
	assert.Equal(t, identity, served)
	// go-xkms v0.68.0-alpha (go-xkms#2933): on the DeviceID certificate path
	// the attested key is the alias key, once the registered DeviceID
	// certificate is confirmed to have issued the alias certificate.
	assert.Equal(t, ev.alias.RawSubjectPublicKeyInfo, verified.AttestedSPKI, "the attested key is the partition's alias key")
	ctx := context.Background()
	record, err := verified.RegistrySnapshot(ctx, verifier)
	require.NoError(t, err)
	require.NoError(t, verified.ConfirmRegistration(ctx, verifier, record))
}

func TestTZPartitionRequestIsAcceptedForItsCertificate(t *testing.T) {
	ev := emitTZEvidence(t, recKeyAuth)
	verified := verifyTZEvidence(t, ev)

	csr := ev.possessionRequest(t, recKeyAuth)

	require.NoError(t, verified.VerifyPossessionCSR(csr, ueidIdentifiers(tzUeidHex), ev.applicationReference(t)))
	require.NoError(t, verified.BindCSRKey(csr))
	assert.Equal(t, ev.alias.RawSubjectPublicKeyInfo, csr.RawSubjectPublicKeyInfo, "the request is for the alias key")
	assert.False(t, ev.key.Equal(csr.PublicKey), "and not for the DeviceID key")
}

func TestTZPartitionRequestRefusedForAnotherNonce(t *testing.T) {
	ev := emitTZEvidence(t, recKeyAuth)
	verified := verifyTZEvidence(t, ev)
	another := emitTZEvidence(t, recAnotherKeyAuth)
	require.Equal(t, ev.alias.RawSubjectPublicKeyInfo, another.alias.RawSubjectPublicKeyInfo, "one boot, one alias key")

	csr := another.possessionRequest(t, recAnotherKeyAuth)

	require.NoError(t, csr.CheckSignature(), "the partition signed this request")
	assert.ErrorIs(t, verified.VerifyPossessionCSR(csr, ueidIdentifiers(tzUeidHex), ev.applicationReference(t)),
		deviceattest01.ErrPossessionNonceMismatch)
}

func TestTZPartitionRequestRefusedForAnotherCertificate(t *testing.T) {
	verified := verifyTZEvidence(t, emitTZEvidence(t, recKeyAuth))
	another := emitTZEvidenceAt(t, recKeyAuth, "3c")

	csr := another.possessionRequest(t, recKeyAuth)

	require.NoError(t, csr.CheckSignature(), "the partition signed this request")
	assert.ErrorIs(t, verified.VerifyPossessionCSR(csr, ueidIdentifiers(tzUeidHex), another.applicationReference(t)),
		deviceattest01.ErrPossessionKeyMismatch)
	assert.Error(t, verified.BindCSRKey(csr), "the certificate would go to another alias key")
}

// The soft provider's evidence says what it is: go-xkms's strictest policy
// (no operational flag tolerated) refuses it for its notSecure state, and for
// nothing else.
func TestTZPartitionEvidenceSaysNotSecure(t *testing.T) {
	ev := emitTZEvidence(t, recKeyAuth)
	strict := tzVerifierWith(t, provisionTZDevice(t, ev, tzUeidHex), tzUeidHex,
		deviceattest01.DICEPolicy{RequireDeviceSignedLeaf: true})

	_, err := deviceattest01.VerifyAttestation(context.Background(), strict, tzRequest(t, ev.cert), recKeyAuth)

	require.Error(t, err)
	assert.ErrorContains(t, err, "notSecure")
	assert.NotErrorIs(t, err, deviceattest01.ErrDeviceNotAuthorized, "the record vouched for the device")
}

func TestTZPartitionEvidenceRefusedForAnotherChallenge(t *testing.T) {
	ev := emitTZEvidence(t, recKeyAuth)
	verifier := tzVerifier(t, provisionTZDevice(t, ev, tzUeidHex), tzUeidHex)

	_, err := deviceattest01.VerifyAttestation(context.Background(), verifier, tzRequest(t, ev.cert), recAnotherKeyAuth)

	assert.ErrorIs(t, err, dice.ErrNonceMismatch, "the certificate carries the other challenge's nonce")
}

func TestTZPartitionEvidenceRefusedForAnotherUeid(t *testing.T) {
	ev := emitTZEvidence(t, recKeyAuth)
	other := "01" + hex.EncodeToString(bytes.Repeat([]byte{0xa5}, 15))

	t.Run("no record for the partition's ueid", func(t *testing.T) {
		verifier := tzVerifier(t, provisionTZDevice(t, ev, other), other)

		_, err := deviceattest01.VerifyAttestation(context.Background(), verifier, tzRequest(t, ev.cert), recKeyAuth)

		assert.ErrorIs(t, err, deviceattest01.ErrDeviceNotAuthorized)
		assert.ErrorIs(t, err, deviceattest01.ErrDeviceNotProvisioned)
		assert.NotErrorIs(t, err, dice.ErrNonceMismatch, "the nonce was right: the refusal is about the ueid")
	})
	t.Run("the DeviceID certificate names another ueid", func(t *testing.T) {
		verifier := tzVerifier(t, provisionTZDevice(t, ev, other), tzUeidHex)

		_, err := deviceattest01.VerifyAttestation(context.Background(), verifier, tzRequest(t, ev.cert), recKeyAuth)

		assert.ErrorIs(t, err, deviceattest01.ErrDeviceNotAuthorized)
		assert.ErrorIs(t, err, deviceattest01.ErrDeviceEndorsementInvalid)
		assert.NotErrorIs(t, err, dice.ErrNonceMismatch, "the nonce was right: the refusal is about the ueid")
	})
}

func TestTZPartitionEvidenceRefusedForAChangedAliasCertificate(t *testing.T) {
	ev := emitTZEvidence(t, recKeyAuth)
	verifier := tzVerifier(t, provisionTZDevice(t, ev, tzUeidHex), tzUeidHex)

	changed := bytes.Clone(ev.cert)
	at := bytes.Index(changed, []byte("tfw Alias"))
	require.GreaterOrEqual(t, at, 0, "the alias subject is in the certificate")
	changed[at] ^= 0x20 // "tfw" -> "Tfw": still parses, signature no longer holds

	_, err := deviceattest01.VerifyAttestation(context.Background(), verifier, tzRequest(t, changed), recKeyAuth)

	assert.ErrorIs(t, err, deviceattest01.ErrDeviceNotAuthorized, "a changed alias certificate is not the one the DeviceID key signed")
	assert.ErrorIs(t, err, deviceattest01.ErrDeviceEndorsementInvalid)
	assert.NotErrorIs(t, err, dice.ErrNonceMismatch)
}
