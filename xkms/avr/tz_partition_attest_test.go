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

import (
	"bytes"
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/x509"
	"encoding/hex"
	"math/big"
	"os"
	"os/exec"
	"path/filepath"
	"testing"

	deviceattest01 "github.com/jeremyhahn/go-xkms/pkg/acme/challenges/device-attest-01"
	"github.com/jeremyhahn/go-xkms/pkg/attestation/dice"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

// tzUeidHex is the UEID go-xkms reads from the partition's alias certificate:
// the RAND type byte, then the emitter's 16-byte attest id (01, 11..1f).
const tzUeidHex = "01" + "01111213141516171819" + "1a1b1c1d1e1f"

// tzRawKeyQuestion is the open go-xkms question that keeps the acceptance
// (and the refusals that need an accepted baseline) skipped. The partition
// path emits a two-tier chain: the alias certificate carries the alias key
// and is signed by the DeviceID key (checked by hand: the DeviceID key from
// TFW_DICE_PSA_DEVICEID_PUB verifies its signature). go-xkms v0.65.0-alpha's
// raw-key path (ProvisionedDevice.DeviceIDKey) requires the alias
// certificate to carry exactly the DeviceID key and refuses with "the
// attested key is not the provisioned DeviceID key"; its endorsement path
// needs a DeviceID certificate the partition does not serve.
const tzRawKeyQuestion = "go-xkms open question (#608 slice 6 gate): device-attest-01's raw-key path " +
	"requires the alias certificate to carry the provisioned DeviceID key; the TF-M partition's alias " +
	"certificate carries the alias key, signed by the DeviceID key, so go-xkms v0.65.0-alpha refuses it " +
	"with \"the attested key is not the provisioned DeviceID key\". Does go-xkms accept a DeviceID-signed " +
	"alias key against a raw DeviceIDKey record?"

// tzEvidence is what the partition path returned for one challenge.
type tzEvidence struct {
	cert []byte // alias certificate DER
	spki []byte // DeviceID key as PKIX SubjectPublicKeyInfo
}

func emitTZEvidence(t *testing.T, keyAuth string) tzEvidence {
	t.Helper()
	dir := os.Getenv("TFWSIM_DIR")
	require.NotEmpty(t, dir, "TFWSIM_DIR names the host build (make xkms-test sets it)")
	bin := filepath.Join(dir, "test_dice_client_psa")

	nonce := deviceattest01.DICENonce(keyAuth)
	out := t.TempDir()
	certPath := filepath.Join(out, "alias.der")
	pubPath := filepath.Join(out, "deviceid.pub")
	cmd := exec.Command(bin, "--emit-alias-cert", hex.EncodeToString(nonce[:]), certPath, pubPath)
	msg, err := cmd.CombinedOutput()
	require.NoError(t, err, "emitter: %s", msg)

	cert, err := os.ReadFile(certPath)
	require.NoError(t, err)
	pub, err := os.ReadFile(pubPath)
	require.NoError(t, err)
	require.Len(t, pub, 64, "the DeviceID key is X||Y on P-256")

	key := &ecdsa.PublicKey{
		Curve: elliptic.P256(),
		X:     new(big.Int).SetBytes(pub[:32]),
		Y:     new(big.Int).SetBytes(pub[32:]),
	}
	spki, err := x509.MarshalPKIXPublicKey(key)
	require.NoError(t, err)
	return tzEvidence{cert: cert, spki: spki}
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
	t.Skip(tzRawKeyQuestion)
	ev := emitTZEvidence(t, recKeyAuth)

	cert, err := x509.ParseCertificate(ev.cert)
	require.NoError(t, err)
	identity, err := deviceattest01.DeviceIdentityFromCertificate(deviceattest01.FormatDICE, cert)
	require.NoError(t, err)
	assert.Equal(t, tzUeidHex, identity, "the identity is the partition's ueid, type byte included")

	verifier := recordedVerifier(t, deviceRegistry{tzUeidHex: {DeviceIDKey: ev.spki}})
	verified, err := deviceattest01.VerifyAttestation(context.Background(), verifier, tzRequest(t, ev.cert), recKeyAuth)
	require.NoError(t, err)
	served, err := verified.DeviceIdentity()
	require.NoError(t, err)
	assert.Equal(t, identity, served)
	require.NoError(t, verified.ConfirmRegistration(context.Background(), verifier))
}

func TestTZPartitionEvidenceRefusedForAnotherChallenge(t *testing.T) {
	t.Skip("needs the accepted baseline: " + tzRawKeyQuestion)
	ev := emitTZEvidence(t, recKeyAuth)
	verifier := recordedVerifier(t, deviceRegistry{tzUeidHex: {DeviceIDKey: ev.spki}})

	_, err := deviceattest01.VerifyAttestation(context.Background(), verifier, tzRequest(t, ev.cert), recAnotherKeyAuth)

	assert.ErrorIs(t, err, dice.ErrNonceMismatch, "the certificate carries the other challenge's nonce")
}

func TestTZPartitionEvidenceRefusedForAnotherUeid(t *testing.T) {
	ev := emitTZEvidence(t, recKeyAuth)
	other := "01" + hex.EncodeToString(bytes.Repeat([]byte{0xa5}, 15))
	verifier := recordedVerifier(t, deviceRegistry{other: {DeviceIDKey: ev.spki}})

	_, err := deviceattest01.VerifyAttestation(context.Background(), verifier, tzRequest(t, ev.cert), recKeyAuth)

	assert.ErrorIs(t, err, deviceattest01.ErrDeviceNotAuthorized)
	assert.ErrorIs(t, err, deviceattest01.ErrDeviceNotProvisioned)
	assert.NotErrorIs(t, err, dice.ErrNonceMismatch, "the nonce was right: the refusal is about the ueid")
}

func TestTZPartitionEvidenceRefusedForAChangedAliasCertificate(t *testing.T) {
	t.Skip("needs the accepted baseline: " + tzRawKeyQuestion)
	ev := emitTZEvidence(t, recKeyAuth)
	verifier := recordedVerifier(t, deviceRegistry{tzUeidHex: {DeviceIDKey: ev.spki}})

	changed := bytes.Clone(ev.cert)
	at := bytes.Index(changed, []byte("tfw Alias"))
	require.GreaterOrEqual(t, at, 0, "the alias subject is in the certificate")
	changed[at] ^= 0x20 // "tfw" -> "Tfw": still parses, signature no longer holds

	_, err := deviceattest01.VerifyAttestation(context.Background(), verifier, tzRequest(t, changed), recKeyAuth)

	assert.Error(t, err, "a changed alias certificate is not the one the DeviceID key signed")
	assert.NotErrorIs(t, err, dice.ErrNonceMismatch)
}
