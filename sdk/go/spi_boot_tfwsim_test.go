// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

//go:build tfwsim

package tfw

import (
	"context"
	"testing"
	"time"

	"github.com/stretchr/testify/assert"
	"github.com/stretchr/testify/require"

	"github.com/jeremyhahn/trusted-firmware/sdk/go/internal/simproc"
)

// The 328P's SPI pins that SPI drives: SS, MOSI and SCK.
var simSPIPins = []uint8{10, 11, 13}

func assertSPIPinsHeld(t *testing.T, d *Device, when string) {
	t.Helper()
	ctx := context.Background()
	for _, pin := range simSPIPins {
		assert.Equal(t, StatusErrReservedPin, asStatus(t, d.SetPinMode(ctx, pin, PinOutput)), "%s: mode of pin %d", when, pin)
		assert.Equal(t, StatusErrReservedPin, asStatus(t, d.Tone(ctx, pin, 1000)), "%s: tone on pin %d", when, pin)
	}
	assert.NoError(t, d.SetPinMode(ctx, 7, PinOutput), "%s: a pin SPI does not use", when)
}

// An image whose external store is on SPI holds the bus from its startup, and
// again after a reset: src/main.c starts the stager on every boot, and the
// simulator must too. tfwsim-prov is the image whose RESET boots in place.
func TestSimStoreHoldsTheSPIPinsAfterEachBoot(t *testing.T) {
	d := New(simproc.Start(t, simproc.Prov), WithTimeout(5*time.Second))
	assertSPIPinsHeld(t, d, "cold boot")
	require.NoError(t, d.Reset(context.Background(), ResetSoft))
	assertSPIPinsHeld(t, d, "after a reset")
}

// An image with no store leaves the pins to GPIO until the first SPI command.
func TestSimWithoutAStoreLeavesTheSPIPinsFreeUntilTheFirstTransfer(t *testing.T) {
	d := New(simproc.Start(t, simproc.OTABoot), WithTimeout(5*time.Second))
	ctx := context.Background()
	for _, pin := range simSPIPins {
		require.NoError(t, d.SetPinMode(ctx, pin, PinOutput), "pin %d before the first transfer", pin)
	}
	_, err := d.SPITransfer(ctx, 10, []byte{0x9f})
	require.NoError(t, err)
	assertSPIPinsHeld(t, d, "after a transfer")
}
