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

package e2e

import (
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/x509"
	"crypto/x509/pkix"
	"math/big"
	"testing"
	"time"

	"github.com/stretchr/testify/require"

	deviceattest01 "github.com/jeremyhahn/go-xkms/pkg/acme/challenges/device-attest-01"
	"github.com/jeremyhahn/go-xkms/pkg/attestation/dice"
)

// aliasLeaf is an alias certificate whose DiceTcbInfo names root in its
// vendorInfo and carries flags, judged the way go-xkms judges a verified
// chain (dice.RootTypeFromPaths).
func aliasLeaf(t *testing.T, root dice.RootType, flags *dice.OperationalFlags) *deviceattest01.VerifiedAttestation {
	t.Helper()
	vendorInfo, err := dice.RootTypeVendorInfo(root)
	require.NoError(t, err)
	ext, err := dice.CreateTcbInfoExtension(&dice.TcbInfo{Vendor: "tfw", VendorInfo: vendorInfo, Flags: flags})
	require.NoError(t, err)
	key, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	require.NoError(t, err)
	template := &x509.Certificate{
		SerialNumber:    big.NewInt(1),
		Subject:         pkix.Name{CommonName: "alias"},
		NotBefore:       time.Now().Add(-time.Hour),
		NotAfter:        time.Now().Add(time.Hour),
		ExtraExtensions: []pkix.Extension{ext},
	}
	der, err := x509.CreateCertificate(rand.Reader, template, template, &key.PublicKey, key)
	require.NoError(t, err)
	leaf, err := x509.ParseCertificate(der)
	require.NoError(t, err)
	judged, err := dice.RootTypeFromPaths([][]*x509.Certificate{{leaf}})
	require.NoError(t, err)
	return &deviceattest01.VerifiedAttestation{Format: deviceattest01.FormatDICE, Leaf: leaf, RootType: judged}
}

// TestSoftRootVerdictRefusesAHardwareRootTemplate: a soft-root run whose
// software-signed alias certificate is the hardware-root template (Codex
// round 3 on #1599) fails the run's verdict; only the soft root's own
// template passes.
func TestSoftRootVerdictRefusesAHardwareRootTemplate(t *testing.T) {
	require.Error(t, softRootVerdict(aliasLeaf(t, dice.RootTypeHardware, &dice.OperationalFlags{})),
		"the hardware-root template")
	require.Error(t, softRootVerdict(aliasLeaf(t, dice.RootTypeHardware, nil)),
		"the hardware-root template with no flags")
	require.Error(t, softRootVerdict(aliasLeaf(t, dice.RootTypeSoftware, &dice.OperationalFlags{})),
		"a software root whose signed flags omit notSecure")
	hardware := aliasLeaf(t, dice.RootTypeHardware, &dice.OperationalFlags{})
	hardware.RootType = dice.RootTypeUnreported // the raw-key record's report
	require.Error(t, softRootVerdict(hardware), "the hardware-root template, root type unreported")
	require.Error(t, softRootVerdict(nil), "no accepted attestation")
	require.NoError(t, softRootVerdict(aliasLeaf(t, dice.RootTypeSoftware, &dice.OperationalFlags{NotSecure: true})),
		"the soft root's template")
}
