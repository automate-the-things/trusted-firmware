//go:build codec_json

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
)

func deviceIDTestKey(t *testing.T) *ecdsa.PrivateKey {
	t.Helper()
	k, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	require.NoError(t, err)
	return k
}

// deviceIDTestCert certifies subject's key under issuer (nil: self-signed).
func deviceIDTestCert(t *testing.T, subject *ecdsa.PrivateKey, issuer *ecdsa.PrivateKey, parent *x509.Certificate, serial int64) ([]byte, *x509.Certificate) {
	t.Helper()
	now := time.Now()
	tmpl := &x509.Certificate{
		SerialNumber: big.NewInt(serial), Subject: pkix.Name{CommonName: "c"},
		NotBefore: now.Add(-time.Hour), NotAfter: now.Add(time.Hour),
		IsCA: true, BasicConstraintsValid: true, KeyUsage: x509.KeyUsageCertSign,
	}
	if parent == nil {
		parent, issuer = tmpl, subject
	}
	der, err := x509.CreateCertificate(rand.Reader, tmpl, parent, &subject.PublicKey, issuer)
	require.NoError(t, err)
	c, err := x509.ParseCertificate(der)
	require.NoError(t, err)
	return der, c
}

func TestDeviceIDOfTheSoftRootIsTheSelfSignedSubjectKey(t *testing.T) {
	id := deviceIDTestKey(t)
	der, leaf := deviceIDTestCert(t, id, nil, nil, 1)
	pub, err := deviceIDOf(leaf, [][]byte{der})
	require.NoError(t, err)
	require.True(t, pub.Equal(&id.PublicKey))
}

func TestDeviceIDOfATwoKeyChainIsTheIssuerKeyNotTheAliasKey(t *testing.T) {
	id, alias := deviceIDTestKey(t), deviceIDTestKey(t)
	idDER, idCert := deviceIDTestCert(t, id, nil, nil, 1)
	leafDER, leaf := deviceIDTestCert(t, alias, id, idCert, 2)
	pub, err := deviceIDOf(leaf, [][]byte{leafDER, idDER})
	require.NoError(t, err)
	require.True(t, pub.Equal(&id.PublicKey))
	require.False(t, pub.Equal(&alias.PublicKey))
}

func TestDeviceIDOfRefusesAChainWithoutTheIssuer(t *testing.T) {
	id, alias, other := deviceIDTestKey(t), deviceIDTestKey(t), deviceIDTestKey(t)
	_, idCert := deviceIDTestCert(t, id, nil, nil, 1)
	otherDER, _ := deviceIDTestCert(t, other, nil, nil, 3)
	leafDER, leaf := deviceIDTestCert(t, alias, id, idCert, 2)
	_, err := deviceIDOf(leaf, [][]byte{leafDER, otherDER})
	require.Error(t, err)
}
