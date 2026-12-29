//go:build tfwsim

// Copyright (c) 2026 Jeremy Hahn
// Copyright (c) 2026 Automate The Things, LLC
//
// This file is part of trusted-firmware.
//
// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package avr

import (
	"bytes"
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/x509"
	"flag"
	"math/big"
	"os"
	"path/filepath"
	"testing"

	deviceattest01 "github.com/jeremyhahn/go-xkms/pkg/acme/challenges/device-attest-01"
	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"
)

var updateDICEPSAGolden = flag.Bool("update-dice-psa", false,
	"rewrite testdata/dice-psa/ from test_dice_client_psa in TFWSIM_DIR")

// The DICE PSA token is a public surface (row #1547, docs/public-surface-stability/):
// the evidence the TF-M partition path returns (include/tfw/dice_psa.h,
// TFW_DICE_PSA_VERSION 1) must stay readable by a verifier after the
// firmware that minted it is replaced. testdata/dice-psa/ keeps one token per
// release, named with the release it stands for:
//
//	<release>-alias.der  the alias certificate test_dice_client_psa
//	                     --emit-alias-cert wrote for the challenge
//	                     DICENonce(recKeyAuth)
//	<release>-deviceid.pub  the DeviceID public key it returned, X||Y on P-256
//	<release>-csr.sig    the r||s ATTEST_CSR returned for the same challenge,
//	                     made with the alias key (#608 slice 9g)
//
// v0.4.0-alpha stands for release 0.4.0-alpha (the VERSION file): it was
// built in a host run of the DICE code at that version, not from a release
// image, since the partition path has no image of its own. Rewrite it with
//
//	make dice-psa-evidence
//	cd xkms && TFWSIM_DIR=$PWD/../build/host go test -tags 'codec_json tfwsim' ./avr/ \
//	  -run '^TestDICEPSAGolden' -update-dice-psa
//
// The tests read each token with the go-xkms that xkms/go.mod pins, as
// TestTZPartitionEvidenceIsAccepted reads a fresh one.
var diceTokenGoldens = []string{"v0.4.0-alpha"}

func readDICEPSAGolden(t *testing.T, release string) tzEvidence {
	t.Helper()
	dir := filepath.Join("testdata", "dice-psa")
	if *updateDICEPSAGolden {
		ev := emitTZEvidence(t, recKeyAuth)
		pub := append(ev.key.X.FillBytes(make([]byte, 32)), ev.key.Y.FillBytes(make([]byte, 32))...)
		require.NoError(t, os.MkdirAll(dir, 0o750))
		require.NoError(t, os.WriteFile(filepath.Join(dir, release+"-alias.der"), ev.cert, 0o600))
		require.NoError(t, os.WriteFile(filepath.Join(dir, release+"-deviceid.pub"), pub, 0o600))
		require.NoError(t, os.WriteFile(filepath.Join(dir, release+"-csr.sig"), ev.csr, 0o600))
	}
	cert, err := os.ReadFile(filepath.Join(dir, release+"-alias.der"))
	require.NoError(t, err)
	pub, err := os.ReadFile(filepath.Join(dir, release+"-deviceid.pub"))
	require.NoError(t, err)
	require.Len(t, pub, 64, "%s: the DeviceID key is X||Y on P-256", release)
	csr, err := os.ReadFile(filepath.Join(dir, release+"-csr.sig"))
	require.NoError(t, err)
	require.Len(t, csr, tfw.CSRSigLen, "%s: ATTEST_CSR answers r||s", release)
	alias, err := x509.ParseCertificate(cert)
	require.NoError(t, err, release)
	key := &ecdsa.PublicKey{
		Curve: elliptic.P256(),
		X:     new(big.Int).SetBytes(pub[:32]),
		Y:     new(big.Int).SetBytes(pub[32:]),
	}
	return tzEvidence{cert: cert, alias: alias, key: key, csr: csr}
}

func TestDICEPSAGoldenTokenIsAccepted(t *testing.T) {
	for _, release := range diceTokenGoldens {
		ev := readDICEPSAGolden(t, release)
		identity, err := deviceattest01.DeviceIdentityFromCertificate(deviceattest01.FormatDICE, ev.alias)
		require.NoError(t, err, release)
		assert.Equal(t, tzUeidHex, identity, "%s: the identity is the partition's ueid", release)

		verifier := tzVerifier(t, provisionTZDevice(t, ev, tzUeidHex), tzUeidHex)
		verified, err := deviceattest01.VerifyAttestation(context.Background(), verifier, tzRequest(t, ev.cert), recKeyAuth)
		require.NoError(t, err, release)
		// go-xkms v0.68.0-alpha (go-xkms#2933): the attested key is the
		// alias key the registered DeviceID certificate issued.
		assert.Equal(t, ev.alias.RawSubjectPublicKeyInfo, verified.AttestedSPKI, "%s: the attested key is the alias key", release)
		csr := ev.possessionRequest(t, recKeyAuth)
		require.NoError(t, verified.VerifyPossessionCSR(csr, ueidIdentifiers(tzUeidHex), ev.applicationReference(t)), release)
	}
}

// The golden is evidence and not a fixture the verifier waves through: the
// same token is refused for another challenge, and with one byte of the
// alias certificate's signed part changed.
func TestDICEPSAGoldenTokenRefusedWhenChanged(t *testing.T) {
	for _, release := range diceTokenGoldens {
		ev := readDICEPSAGolden(t, release)
		verifier := tzVerifier(t, provisionTZDevice(t, ev, tzUeidHex), tzUeidHex)

		_, err := deviceattest01.VerifyAttestation(context.Background(), verifier, tzRequest(t, ev.cert), "another-token.recorded-thumbprint")
		require.Error(t, err, "%s: another challenge", release)

		at := bytes.Index(ev.cert, ev.alias.RawTBSCertificate) + len(ev.alias.RawTBSCertificate) - 1
		changed := bytes.Clone(ev.cert)
		changed[at] ^= 0x01
		_, err = deviceattest01.VerifyAttestation(context.Background(), verifier, tzRequest(t, changed), recKeyAuth)
		require.Error(t, err, "%s: the alias certificate's last signed byte changed", release)
	}
}
