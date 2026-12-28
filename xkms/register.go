// Copyright (c) 2026 Jeremy Hahn
// Copyright (c) 2026 Automate The Things, LLC
//
// This file is part of trusted-firmware.

package xkms

import (
	"github.com/jeremyhahn/trusted-firmware/xkms/avr"

	goxkms "github.com/jeremyhahn/go-xkms/pkg/xkms"
)

// AVRBackendType is the go-xkms backend type the AVR backend registers under:
// "tfw".
const AVRBackendType = avr.BackendType

// AVRLegacyBackendType is the second name the AVR backend registers under,
// "avr", so Key IDs and configurations written before the rename still
// resolve; go-xkms v0.67.0-alpha no longer compiles in a backend of its own
// under that name.
const AVRLegacyBackendType = avr.LegacyBackendType

// The keys of the AVR backend's entry in AutoConfig.BackendConfigs["tfw"].
const (
	// AVRConfigKeyDevice is the attached *tfw.Device. Required.
	AVRConfigKeyDevice = avr.ConfigKeyDevice

	// AVRConfigKeyConfig is the backend's *AVRConfig. Optional.
	AVRConfigKeyConfig = avr.ConfigKeyConfig
)

// init registers the AVR backend with go-xkms, so importing this package --
// blank, if nothing else is needed from it -- makes "tfw" and "avr" backend
// types AutoInitialize constructs from AutoConfig.BackendConfigs.
//
// A refused registration panics. It means another module already holds the
// name, and the alternative is a process that starts with the backend silently
// missing and fails later, on a device, at a distance from the cause.
func init() {
	mustRegister(RegisterAVRBackend())
	mustRegister(RegisterAVRLegacyBackend())
}

// mustRegister panics on a refused registration, for init.
func mustRegister(err error) {
	if err != nil {
		panic(err)
	}
}

// RegisterAVRBackend registers the AVR backend with go-xkms's registry hook.
// init has already called it; a second call is refused with an error that
// satisfies errors.Is(err, types.ErrBackendTypeRegistered), as go-xkms refuses
// every name registered twice.
func RegisterAVRBackend() error {
	return goxkms.RegisterExternalBackend(goxkms.ExternalBackend{
		Type:    goxkms.BackendType(avr.BackendType),
		Factory: avr.NewKeyProvider,
	})
}

// RegisterAVRLegacyBackend registers the AVR backend under "avr" as well, with
// a factory whose backend reports that type. init has already called it; a
// second call is refused like RegisterAVRBackend's.
func RegisterAVRLegacyBackend() error {
	return goxkms.RegisterExternalBackend(goxkms.ExternalBackend{
		Type:    goxkms.BackendType(avr.LegacyBackendType),
		Factory: avr.NewLegacyKeyProvider,
	})
}
