// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package main

import (
	"context"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"errors"
	"fmt"

	tfw "github.com/jeremyhahn/trusted-firmware/sdk/go"
)

// offDeviceID is the serial's place in the evidence (src/caps/attest.c), which
// AUTH_RESPONSE's signed message names.
const offDeviceID = 17

// operatorCheck opens the operator session with the key in file, on an image
// that links it. A read of the reserved EEPROM needs the session, so it is
// refused before, refused after a signature by a key the device does not hold,
// and answered once the operator's own has been taken.
func operatorCheck(ctx context.Context, d *tfw.Device, caps *tfw.Caps, file string) {
	if !caps.Has(tfw.FeatureAuthSession) {
		fail("caps", fmt.Errorf("features 0x%08x: no operator session", caps.Features))
	}
	key, err := loadP256(file)
	if err != nil {
		fail("operator", err)
	}
	stranger, err := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if err != nil {
		fail("operator", err)
	}
	ev, err := d.Attest(ctx, make([]byte, tfw.AttestNonceLen))
	if err != nil {
		fail("operator", err)
	}
	serial := ev[offDeviceID : offDeviceID+tfw.SerialLen]

	closed := func(when string) {
		if _, err := d.EEPROMRead(ctx, 0, 4); !errors.Is(err, tfw.StatusErrAuthRequired) {
			fail("operator", fmt.Errorf("a reserved read %s answered %v, want %v", when, err, tfw.StatusErrAuthRequired))
		}
	}
	open := func(k *ecdsa.PrivateKey) error {
		nonce, err := d.AuthChallenge(ctx)
		if err != nil {
			return err
		}
		return d.AuthResponse(ctx, k, nonce, serial)
	}

	closed("before the session")
	if err := open(stranger); !errors.Is(err, tfw.StatusErrCrypto) {
		fail("operator", fmt.Errorf("a stranger's signature answered %v, want %v", err, tfw.StatusErrCrypto))
	}
	closed("after a stranger's signature")
	if err := open(key); err != nil {
		fail("operator", fmt.Errorf("the operator's signature: %w", err))
	}
	if _, err := d.EEPROMRead(ctx, 0, 4); err != nil {
		fail("operator", fmt.Errorf("a reserved read inside the session: %w", err))
	}
	fmt.Println("wirecheck: operator session: refused to a stranger, opened by the operator's key")
}
