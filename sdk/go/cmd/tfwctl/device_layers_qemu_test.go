// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

//go:build qemu

package main

import (
	"context"
	"encoding/hex"
	"os"
	"strings"
	"testing"

	"github.com/stretchr/testify/require"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/jeremyhahn/trusted-firmware/sdk/go/internal/peer"
)

// qemuReferenceEnv names the reference CoSWID the host wrote beside the image
// the row boots.
const qemuReferenceEnv = "TFW_QEMU_REFERENCE"

// qemuLayersEnv gives the layers the host read from the signed images the row
// boots, each as name=measurement in hex, in the claims set's order.
const qemuLayersEnv = "TFW_QEMU_LAYERS"

// qemuLayers returns the layers of the version-3 certificate dev mints. Only a
// version-3 claims set decodes.
func qemuLayers(t *testing.T, dev *tfw.Device) ([]byte, tfw.DeviceLayerSet) {
	t.Helper()
	nonce := make([]byte, tfw.AliasNonceLen)
	for i := range nonce {
		nonce[i] = byte(0x30 + i)
	}
	cert, err := dev.AttestCert(context.Background(), nonce)
	require.NoError(t, err, "ATTEST_CERT")
	uccs, err := tfw.AliasUCCS(cert)
	require.NoError(t, err)
	set, err := tfw.DeviceLayers(uccs)
	require.NoError(t, err, "the certificate's claims set is not a version-3 one")
	return uccs, set
}

// The version-3 row's image: the MPS2 image with the security-event
// record, built with ALIAS_UCCS_V3=1 and no application. Its certificate must
// be a version-3 one, which DeviceLayers alone accepts: one layer, "fw", with
// the measurement the running image's evidence frame carries and the digest the
// reference CoSWID gives the host for that image. It must carry a
// record digest too; TestFirmwareAliasCarriesTheRecordDigest, which the same
// row runs on this image, compares that digest with the record's.
func TestQEMUVersion3NamesTheRunningFirmware(t *testing.T) {
	target, err := peer.FromEnv()
	require.NoError(t, err)
	require.NotEmpty(t, target.QMP,
		"%s names no QMP socket: run `make cortex-m-qemu-v3-wire`, which starts this test", peer.ResetEnv)
	path := os.Getenv(qemuReferenceEnv)
	require.NotEmpty(t, path,
		"%s names no reference CoSWID: run `make cortex-m-qemu-v3-wire`, which sets it", qemuReferenceEnv)
	ref, err := os.ReadFile(path)
	require.NoError(t, err)
	want, err := referenceFirmware(ref)
	require.NoError(t, err)
	_, dev := qemuBoot(t, target)

	uccs, set := qemuLayers(t, dev)
	require.Len(t, set.Layers, 1, "an image without an application has one layer")
	require.Equal(t, "fw", set.Layers[0].Name)
	require.Equal(t, qemuRunning(t, dev), hex.EncodeToString(set.Layers[0].Measurement[:]),
		"the fw layer is not the running image's measurement")
	require.Equal(t, hex.EncodeToString(want), hex.EncodeToString(set.Layers[0].Measurement[:]),
		"the fw layer is not the digest in %s", path)

	_, ok, err := tfw.SecurityEventDigest(uccs)
	require.NoError(t, err)
	require.True(t, ok, "the claims set carries no record digest")
}

// The TF-M row's images, both built with ALIAS_UCCS_V3=1: TF-M's secure image,
// which mints the certificate, and our firmware as the non-secure one. The
// certificate names both, "fw" and "s", each with the hash the host read from
// the signed image, and no third layer.
func TestQEMUTFMVersion3NamesBothImages(t *testing.T) {
	target, err := peer.FromEnv()
	require.NoError(t, err)
	require.NotEmpty(t, target.QMP,
		"%s names no QMP socket: run `make integration-test-tfm-wire`, which starts this test", peer.ResetEnv)
	want := os.Getenv(qemuLayersEnv)
	require.NotEmpty(t, want,
		"%s names no layers: run `make integration-test-tfm-wire`, which sets it", qemuLayersEnv)
	_, dev := qemuBoot(t, target)

	_, set := qemuLayers(t, dev)
	got := make([]string, len(set.Layers))
	for i, l := range set.Layers {
		got[i] = l.Name + "=" + hex.EncodeToString(l.Measurement[:])
	}
	require.Equal(t, want, strings.Join(got, " "), "the certificate's layers are not the two signed images")
}
