// Copyright (c) 2026 Jeremy Hahn
// Copyright (c) 2026 Automate The Things, LLC
//
// This file is part of trusted-firmware.

// Package registration_test pins what a consumer gets from a BLANK import of
// the adapter module and nothing else: the AVR backend registered with
// go-xkms under "tfw" and the legacy "avr", constructed by AutoInitialize from
// its BackendConfigs entry, and the name held against a second claim.
//
// It is its own package so the import below is the only one that could have
// registered anything.
package registration_test

import (
	"bytes"
	"context"
	"crypto"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"encoding/binary"
	"io"
	"log/slog"
	"testing"
	"time"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
	"github.com/jeremyhahn/trusted-firmware/xkms/avr"

	"github.com/jeremyhahn/go-xkms/pkg/types"
	goxkms "github.com/jeremyhahn/go-xkms/pkg/xkms"

	_ "github.com/jeremyhahn/trusted-firmware/xkms"
)

const tfwType = "tfw"

func TestBlankImportMakesTFWABackendType(t *testing.T) {
	assert.True(t, goxkms.BackendType(tfwType).IsValid())
	assert.True(t, goxkms.IsBackendSupported(tfwType))
	assert.Contains(t, goxkms.SupportedBackends(), goxkms.BackendType(tfwType))

	_, err := goxkms.RequireBackend(tfwType)
	assert.NoError(t, err)

	// The type is also the store type of every key the backend holds, and a
	// Key ID naming it parses.
	assert.True(t, types.StoreType(tfwType).IsValid())
	assert.Equal(t, types.StoreType(tfwType), types.ParseStoreType(tfwType))
	backend, _, _, _, err := goxkms.ParseKeyID("tfw:idevid:ecdsa-p256:device-identity")
	require.NoError(t, err)
	assert.Equal(t, tfwType, backend)
}

// capsLink is a device that answers CAPS as a secure-element board and every
// other command as unknown, framed by the SDK's own encoder: all the backend
// asks of a device to be constructed. What it does with the device afterwards
// is xkms/avr's to pin.
//
// A non-nil point is the identity key's public point, X||Y, and PROV_PUBKEY
// answers with it, so a key lookup through go-xkms reaches the device.
type capsLink struct {
	rx    bytes.Buffer
	point []byte
}

func (l *capsLink) Write(p []byte) (int, error) {
	f, _, err := tfw.Decode(p)
	if err != nil {
		return 0, err
	}
	status, payload := tfw.StatusErrUnknownCmd, []byte(nil)
	if f.Cmd() == tfw.CmdCaps {
		// protocol 2.0, firmware 0.2.0, board 1, 22 pins, 8 slots, the
		// largest payload, the secure-element tier, GPIO|ATTEST and ES256.
		payload = []byte{2, 0, 0, 2, 0, 0x01, 22, 8, tfw.MaxPayload, byte(tfw.CryptoSecureElement), 0, 0, 0, 0, 0, 0}
		binary.LittleEndian.PutUint32(payload[10:14], tfw.FeatureGPIO|tfw.FeatureAttest)
		binary.LittleEndian.PutUint16(payload[14:16], uint16(tfw.AlgECDSAP256SHA256))
		status = tfw.StatusOK
	}
	if f.Cmd() == tfw.CmdProvPubKey && l.point != nil {
		payload, status = l.point, tfw.StatusOK
	}
	resp, err := tfw.EncodeResponse(f.Seq, f.Cmd(), status, payload)
	if err != nil {
		return 0, err
	}
	l.rx.Write(resp)
	return len(p), nil
}

func (l *capsLink) Read(p []byte) (int, error) { return l.rx.Read(p) }

func TestAutoInitializeConstructsTheAVRBackend(t *testing.T) {
	device := tfw.New(&capsLink{}, tfw.WithTimeout(time.Second))
	config := avr.DefaultConfig()
	config.Logger = slog.New(slog.NewTextHandler(io.Discard, nil))

	goxkms.Reset()
	t.Cleanup(func() {
		_ = goxkms.Close()
		goxkms.Reset()
	})

	require.NoError(t, goxkms.AutoInitialize(&goxkms.AutoConfig{
		BackendConfigs: map[goxkms.BackendType]map[string]interface{}{
			tfwType: {
				avr.ConfigKeyDevice: device,
				avr.ConfigKeyConfig: config,
			},
		},
	}))

	backend, err := goxkms.GetBackend(tfwType)
	require.NoError(t, err, "AutoInitialize did not construct the tfw backend")
	require.NotNil(t, backend.KeyProvider())

	assert.Equal(t, types.BackendType(tfwType), backend.KeyProvider().Type())
	assert.IsType(t, &avr.Backend{}, backend.KeyProvider())
	assert.Equal(t, types.StoreType(tfwType), backend.Type())
}

// go-xkms v0.67.0-alpha removed its built-in "avr" backend; the adapter claims
// the name, so a Key ID stored as "avr:..." still parses, names a backend
// AutoInitialize builds from BackendConfigs["avr"], and resolves to it.
func TestAnExistingAVRKeyIDResolvesThroughAutoInitialize(t *testing.T) {
	const avrType = "avr"
	assert.True(t, goxkms.IsBackendSupported(avrType))
	assert.True(t, types.StoreType(avrType).IsValid())

	identity, point := deviceIdentity(t)
	device := tfw.New(&capsLink{point: point}, tfw.WithTimeout(time.Second))
	config := avr.DefaultConfig()
	config.Logger = slog.New(slog.NewTextHandler(io.Discard, nil))

	goxkms.Reset()
	t.Cleanup(func() {
		_ = goxkms.Close()
		goxkms.Reset()
	})

	require.NoError(t, goxkms.AutoInitialize(&goxkms.AutoConfig{
		BackendConfigs: map[goxkms.BackendType]map[string]interface{}{
			avrType: {
				avr.ConfigKeyDevice: device,
				avr.ConfigKeyConfig: config,
			},
		},
	}))

	backend, err := goxkms.GetBackend(avrType)
	require.NoError(t, err, "AutoInitialize did not construct the avr backend")
	require.NotNil(t, backend.KeyProvider())
	assert.IsType(t, &avr.Backend{}, backend.KeyProvider())
	assert.Equal(t, types.BackendType(avrType), backend.KeyProvider().Type())
	assert.Equal(t, types.StoreType(avrType), backend.Type())

	// The Key ID a deployment stored names the configured key, and looking it
	// up returns the device's own key, read from the element.
	kid := "avr:idevid:ecdsa-p256:" + config.KeyCN
	name, _, _, _, err := goxkms.ParseKeyID(kid)
	require.NoError(t, err)
	require.Equal(t, avrType, name)
	key, err := goxkms.KeyByID(context.Background(), kid)
	require.NoError(t, err, "the stored avr Key ID did not resolve to the device key")
	requireDeviceKey(t, key, identity)
}

// A key listed by the "avr" or the "tfw" provider names that provider, so
// handing the listed attributes back to Key reaches the device even when the
// default backend is another one: a software key of the same name must not
// answer for it.
func TestListedKeysRouteBackToTheirBackend(t *testing.T) {
	for _, name := range []string{"avr", tfwType} {
		t.Run(name, func(t *testing.T) {
			identity, point := deviceIdentity(t)
			device := tfw.New(&capsLink{point: point}, tfw.WithTimeout(time.Second))
			config := avr.DefaultConfig()
			config.Logger = slog.New(slog.NewTextHandler(io.Discard, nil))

			goxkms.Reset()
			t.Cleanup(func() {
				_ = goxkms.Close()
				goxkms.Reset()
			})
			require.NoError(t, goxkms.AutoInitialize(&goxkms.AutoConfig{
				DefaultBackend: "software",
				BackendConfigs: map[goxkms.BackendType]map[string]interface{}{
					goxkms.BackendType(name): {
						avr.ConfigKeyDevice: device,
						avr.ConfigKeyConfig: config,
					},
				},
			}))

			backend, err := goxkms.GetBackend(name)
			require.NoError(t, err)
			listed, err := backend.KeyProvider().ListKeys(context.Background())
			require.NoError(t, err)
			require.Len(t, listed, 1)
			assert.Equal(t, name, listed[0].Backend)

			resolved, err := goxkms.BackendFor(listed[0])
			require.NoError(t, err)
			assert.Same(t, backend.KeyProvider(), resolved.KeyProvider(),
				"the listed attributes resolved to another backend than the one that listed them")
			key, err := goxkms.Key(context.Background(), listed[0])
			require.NoError(t, err)
			requireDeviceKey(t, key, identity)
		})
	}
}

// deviceIdentity is a P-256 identity key for the fake device and its public
// point in the element's wire form, X||Y.
func deviceIdentity(t *testing.T) (*ecdsa.PublicKey, []byte) {
	t.Helper()
	priv, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	require.NoError(t, err)
	uncompressed, err := priv.PublicKey.Bytes()
	require.NoError(t, err)
	return &priv.PublicKey, uncompressed[1:]
}

// requireDeviceKey asserts key is a handle on the device's identity: its
// public key is the point the element answered PROV_PUBKEY with, which no
// key of another backend carries. go-xkms hands back the backend's
// *avr.DeviceKey from KeyByID and wraps it in an opaque key from Key.
func requireDeviceKey(t *testing.T, key crypto.PrivateKey, identity *ecdsa.PublicKey) {
	t.Helper()
	handle, ok := key.(interface{ Public() crypto.PublicKey })
	require.True(t, ok, "the lookup returned a %T, which names no public key", key)
	pub, ok := handle.Public().(*ecdsa.PublicKey)
	require.True(t, ok, "the lookup returned a %T key, not the device's P-256 key", handle.Public())
	assert.True(t, pub.Equal(identity), "the lookup returned another key than the device's")
}
