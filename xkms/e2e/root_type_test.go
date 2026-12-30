//go:build codec_json

// Copyright (c) 2026 Jeremy Hahn
// SPDX-License-Identifier: AGPL-3.0-only

package e2e

import (
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/x509"
	"math/big"
	"testing"
	"time"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/tfwsim"
	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"

	deviceattest01 "github.com/jeremyhahn/go-xkms/pkg/acme/challenges/device-attest-01"
	"github.com/jeremyhahn/go-xkms/pkg/attestation/dice"
)

// The root type the firmware's alias certificate declares (#48, slice 7 step
// 4), read by go-xkms itself. go-xkms reads the DiceTcbInfo vendorInfo only
// from the certificates on a path that verified to a trusted root (CA m452),
// so each case verifies a firmware-emitted alias certificate through
// dice.Verify with the device's DeviceID as that root: the endorsed DeviceID
// path. Without the root the same chain reports RootTypeUnreported, the
// negative kept beside the positive.

// deviceIDRoot is a trust anchor for the DeviceID key pub, named as the alias
// certificate names its issuer. The device keeps no certificate of its own;
// an operator that endorses a DeviceID configures one like this. Its own
// signature is a throwaway key's: crypto/x509 authenticates the chain up to a
// configured root and never the root's signature, so what anchors the chain is
// the root's name and key, exactly the DeviceID's.
func deviceIDRoot(t *testing.T, leaf *x509.Certificate, pub *ecdsa.PublicKey) *x509.Certificate {
	t.Helper()
	signer, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	require.NoError(t, err)
	tmpl := &x509.Certificate{
		SerialNumber:          big.NewInt(1),
		RawSubject:            leaf.RawIssuer,
		NotBefore:             time.Date(2000, 1, 1, 0, 0, 0, 0, time.UTC),
		NotAfter:              time.Date(9999, 12, 31, 23, 59, 59, 0, time.UTC),
		IsCA:                  true,
		BasicConstraintsValid: true,
		KeyUsage:              x509.KeyUsageCertSign,
	}
	der, err := x509.CreateCertificate(rand.Reader, tmpl, tmpl, pub, signer)
	require.NoError(t, err)
	root, err := x509.ParseCertificate(der)
	require.NoError(t, err)
	return root
}

// verifyRootType runs dice.Verify over the alias certificate the device mints
// for nonce, anchored at a DeviceID root for deviceID when anchored is set,
// and returns the root type go-xkms established.
func verifyRootType(t *testing.T, element *diceElement, deviceID *ecdsa.PublicKey, permitted dice.OperationalFlags, anchored bool) dice.RootType {
	t.Helper()
	ev, _, err := verifyAlias(t, element, deviceID, permitted, anchored)
	require.NoError(t, err)
	return ev.RootType
}

// verifyAlias has the element attest and verifies its alias certificate
// with dice.Verify, anchored at the DeviceID or not. It also reports whether
// the claims set is version 2 (it carries the security-event record digest),
// which go-xkms refuses unanchored.
func verifyAlias(t *testing.T, element *diceElement, deviceID *ecdsa.PublicKey, permitted dice.OperationalFlags, anchored bool) (*dice.Evidence, bool, error) {
	t.Helper()
	nonce := deviceattest01.DICENonce("root-type")
	att, err := element.attest(nonce)
	require.NoError(t, err)
	leaf, err := x509.ParseCertificate(att.CertificateDER)
	require.NoError(t, err, "the firmware's alias certificate does not parse")
	uccs, err := tfw.AliasUCCS(att.CertificateDER)
	require.NoError(t, err)
	_, v2, err := tfw.SecurityEventDigest(uccs)
	require.NoError(t, err)

	opts := &dice.VerifyOptions{
		ExpectedNonce:           nonce,
		RequireTcbInfo:          true,
		RequireDeviceSignedLeaf: true,
		PermittedFlags:          permitted,
	}
	if anchored {
		roots := x509.NewCertPool()
		roots.AddCert(deviceIDRoot(t, leaf, deviceID))
		opts.TrustedRoots = roots
	}
	ev, err := dice.Verify([]*x509.Certificate{leaf}, opts)
	return ev, v2, err
}

func TestAliasCertificateRootTypeThroughDiceVerify(t *testing.T) {
	for _, tc := range []struct {
		name      string
		open      func(*testing.T) *tfw.Device
		permitted dice.OperationalFlags
		deviceID  func(*testing.T) *ecdsa.PublicKey
		want      dice.RootType
	}{
		{
			// The element tier: the UDS is in the secure element, the
			// DeviceID the simulator's pinned point.
			name:     "element",
			open:     func(t *testing.T) *tfw.Device { return tfwsim.StartElement(t) },
			deviceID: func(*testing.T) *ecdsa.PublicKey { return tfwsim.TestDeviceIDPublicKey() },
			want:     dice.RootTypeHardware,
		},
		{
			// The soft root: the UDS is in flash, and the chain says so
			// (notSecure, which this relying party permits, and the software
			// vendorInfo).
			name:      "soft",
			open:      startSoftSerial,
			permitted: notSecurePermitted,
			deviceID:  softFactoryDeviceID,
			want:      dice.RootTypeSoftware,
		},
	} {
		t.Run(tc.name, func(t *testing.T) {
			deviceID := tc.deviceID(t)
			element := newDiceElementOn(t, tc.open(t), tc.permitted, deviceID)

			require.Equal(t, tc.want, verifyRootType(t, element, deviceID, tc.permitted, true),
				"go-xkms's root type for a chain anchored at the DeviceID")
			ev, v2, err := verifyAlias(t, element, deviceID, tc.permitted, false)
			if v2 {
				// A version-2 claims set (the simulator's default template) is
				// never read unanchored: the verifier refuses it outright.
				require.ErrorIs(t, err, dice.ErrClaimsSetV2Unanchored)
				assert.Nil(t, ev, "a refused version-2 chain yields no evidence")
			} else {
				// A version-1 claims set verifies unanchored, with no root type.
				require.NoError(t, err)
				require.Equal(t, dice.RootTypeUnreported, ev.RootType,
					"an unanchored chain must report no root type, whatever it declares")
			}
		})
	}
}
