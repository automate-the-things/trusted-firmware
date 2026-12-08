// SPDX-License-Identifier: AGPL-3.0-or-later
// SPDX-License-Identifier: commercial

package tfw

import (
	"context"
	"encoding/binary"
	"testing"
	"time"
)

// Fuzzing the host side, which is the side that parses bytes it did not write.
//
// WHY THIS EXISTS, CONCRETELY. Device.ProvInfo panicked on every legal reply --
// it bounds-checked at 36 bytes and then indexed 90 and 91 -- and shipped in a
// tagged release because provision.go had no test. A fuzz target over the reply
// parsers is precisely the thing that finds that class: an index computed from
// one constant while the bound was computed from another.
//
// The device is not the only thing that can put bytes on this link. Anything
// that can reach the serial port can, and the host must not panic on any of
// them. "It crashed" is a denial of service in a process that may be a
// gateway attesting a fleet.
//
// These run as ordinary tests over their seed corpus under `go test`, so they
// cost nothing in CI and still catch a regression against the seeds. A real
// campaign is `go test -fuzz=FuzzDecode -fuzztime=5m`.

// FuzzDecode drives the framer with arbitrary bytes.
//
// The C framer has an equivalent -- test_random_bytes_never_overrun_or_wedge_the_framer
// -- but that one uses a fixed seed and a fixed iteration count, so it explores
// the same path every run. Coverage-guided fuzzing explores the paths the seed
// never reaches.
func FuzzDecode(f *testing.F) {
	// Seeds: a well-formed frame, a truncated one, one claiming a length it
	// does not have, and the start byte alone.
	good, err := EncodeRequest(1, CmdPing, []byte("hi"))
	if err != nil {
		f.Fatal(err)
	}
	f.Add(good)
	f.Add(good[:len(good)-1])
	f.Add([]byte{0xA5, 0xFF, 0x01, 0x01})
	f.Add([]byte{0xA5})
	f.Add([]byte{})

	f.Fuzz(func(t *testing.T, data []byte) {
		frame, n, err := Decode(data)
		if err != nil {
			return
		}
		// A successful decode must consume bytes that exist, and must not
		// report a payload longer than what it was given. Either would mean a
		// length field was trusted over the buffer -- the FieldTooLongError
		// hazard this protocol's length bounds exist to exclude.
		if n < 0 || n > len(data) {
			t.Fatalf("decode consumed %d of %d bytes", n, len(data))
		}
		if len(frame.Payload) > len(data) {
			t.Fatalf("payload is %d bytes from a %d-byte input", len(frame.Payload), len(data))
		}
	})
}

func fuzzDevice(payload []byte, status Status) *Device {
	return New(&cannedLink{status: status, payload: payload})
}

// fuzzPulseEdges is the max_edges FuzzReplyParsers asks PULSE_CAPTURE for.
const fuzzPulseEdges = 8

// replyParser is one Device method FuzzReplyParsers drives, by name, with
// fixed valid arguments, so the reply is the only input that varies.
type replyParser struct {
	name string
	call func(context.Context, *Device) error
}

// replyParsers is every Device method that reads a reply payload, and the
// list fuzz_reach_test.go checks the exported methods against. The OTA_*
// methods, Upload and StageImage are row #618's; the HSM_* methods are rows
// #50 and #283's: see fuzzExempt.
var replyParsers = []replyParser{
	{"Ping", func(ctx context.Context, d *Device) error { _, err := d.Ping(ctx, []byte{1, 2, 3}); return err }},
	{"Caps", func(ctx context.Context, d *Device) error { _, err := d.Caps(ctx); return err }},
	{"PinInfo", func(ctx context.Context, d *Device) error { _, err := d.PinInfo(ctx, 13); return err }},
	{"SysInfo", func(ctx context.Context, d *Device) error { _, err := d.SysInfo(ctx); return err }},
	{"AppInfo", func(ctx context.Context, d *Device) error { _, err := d.AppInfo(ctx); return err }},
	{"AppCommand", func(ctx context.Context, d *Device) error { _, err := d.AppCommand(ctx, 1, []byte{2}); return err }},
	{"DigitalRead", func(ctx context.Context, d *Device) error { _, err := d.DigitalRead(ctx, 13); return err }},
	{"TimerSet", func(ctx context.Context, d *Device) error {
		_, err := d.TimerSet(ctx, 13, true, time.Second)
		return err
	}},
	{"TimerQuery", func(ctx context.Context, d *Device) error { _, err := d.TimerQuery(ctx, 13); return err }},
	{"AnalogRead", func(ctx context.Context, d *Device) error { _, err := d.AnalogRead(ctx, 0); return err }},
	{"EEPROMRead", func(ctx context.Context, d *Device) error { _, err := d.EEPROMRead(ctx, 0, EEPROMChunk); return err }},
	{"PulseIn", func(ctx context.Context, d *Device) error {
		_, err := d.PulseIn(ctx, 2, true, time.Millisecond)
		return err
	}},
	{"PulseCapture", func(ctx context.Context, d *Device) error {
		_, err := d.PulseCapture(ctx, 2, true, fuzzPulseEdges, time.Millisecond)
		return err
	}},
	{"I2CTransfer", func(ctx context.Context, d *Device) error {
		_, err := d.I2CTransfer(ctx, 0x50, []byte{0}, 4)
		return err
	}},
	{"SPITransfer", func(ctx context.Context, d *Device) error {
		_, err := d.SPITransfer(ctx, 10, []byte{1, 2, 3, 4})
		return err
	}},
	{"OneWireReset", func(ctx context.Context, d *Device) error { _, err := d.OneWireReset(ctx, 4); return err }},
	{"OneWireRead", func(ctx context.Context, d *Device) error { _, err := d.OneWireRead(ctx, 4, EEPROMChunk); return err }},
	{"ReadNetConfig", func(ctx context.Context, d *Device) error { _, err := d.ReadNetConfig(ctx); return err }},
	{"ProvInfo", func(ctx context.Context, d *Device) error { _, err := d.ProvInfo(ctx); return err }},
	{"ProvGenKey", func(ctx context.Context, d *Device) error { _, err := d.ProvGenKey(ctx, SlotDeviceID); return err }},
	{"ProvPubKey", func(ctx context.Context, d *Device) error { _, err := d.ProvPubKey(ctx, SlotDeviceID); return err }},
	{"ProvWritePubKey", func(ctx context.Context, d *Device) error {
		return d.ProvWritePubKey(ctx, SlotSecureBootKey, make([]byte, 64))
	}},
	{"AuthChallenge", func(ctx context.Context, d *Device) error { _, err := d.AuthChallenge(ctx); return err }},
	{"Attest", func(ctx context.Context, d *Device) error {
		_, err := d.Attest(ctx, make([]byte, AttestNonceLen))
		return err
	}},
	{"AttestCert", func(ctx context.Context, d *Device) error {
		_, err := d.AttestCert(ctx, make([]byte, AliasNonceLen))
		return err
	}},
	{"AttestCSR", func(ctx context.Context, d *Device) error {
		_, err := d.AttestCSR(ctx, [AliasNonceLen]byte{})
		return err
	}},
}

// FuzzReplyParsers is the target that would have caught the ProvInfo panic.
//
// Every one of these takes a reply it did not construct and indexes into it. A
// panic in any of them is a host a malicious or malfunctioning device can
// crash, so the assertion is simply that none of them panics -- an error is a
// correct outcome and the expected one for almost every input.
func FuzzReplyParsers(f *testing.F) {
	f.Add([]byte{})
	f.Add(make([]byte, 14)) // a legacy CAPS board header
	f.Add(make([]byte, 16)) // a current one
	f.Add(make([]byte, 36)) // the PROV_INFO reply that used to be read past
	f.Add(make([]byte, 38)) // the one that is correct now
	f.Add(make([]byte, 6))  // a CAPS pin page
	f.Add(make([]byte, 64)) // a full payload
	// Mutations attest_mutate_test.go found taken: an ATTEST page one byte
	// long, an ATTEST_CERT page one byte long, and one whose total is lower
	// than the bytes the pages carry.
	attestLong := []byte{0x00, 0xa4}
	certLong := []byte{0x00, 0x18, 0x01}
	certLow := []byte{0x00, 0x00, 0x01}
	for i := range 60 {
		if i < 48 {
			attestLong = append(attestLong, byte(i))
		}
		certLong = append(certLong, byte(i*3))
		certLow = append(certLow, byte(i*3))
	}
	f.Add(append(attestLong, 0x00))
	f.Add(append(certLong, 0x00))
	f.Add(certLow)
	// An ATTEST_CERT page under another page's number.
	f.Add(append([]byte{0x05}, certLong[1:]...))

	// Each reply at its documented length (docs/wire-protocol/api.md) and one
	// byte short of it.
	for _, n := range []int{
		1,                    // DIGITAL_READ, TIMER_SET, ONEWIRE_RESET
		2,                    // ANALOG_READ
		4,                    // PULSE_IN; I2C_XFER and SPI_XFER as called below
		timerQueryLen,        // TIMER_QUERY
		EEPROMChunk,          // EEPROM_READ, ONEWIRE_READ as called below
		AuthNonceLen,         // AUTH_CHALLENGE
		NetConfigLen,         // the network block READ_NET_CONFIG decodes
		appInfoLen,           // APP_INFO
		1 + 2*fuzzPulseEdges, // PULSE_CAPTURE, every edge asked for
	} {
		f.Add(make([]byte, n))
		f.Add(make([]byte, n-1))
	}
	pulses := make([]byte, 1+2*fuzzPulseEdges)
	pulses[0] = fuzzPulseEdges
	f.Add(pulses)
	f.Add(pulses[:len(pulses)-1])
	// A CAPS header claiming ATTEST_CSR that is also 64 bytes long, so the one
	// canned reply gets AttestCSR past its CAPS check to the signature; and
	// one byte short of it.
	csr := make([]byte, ecdsaRawSigLen)
	csr[0] = byte(ProtoVersionMajor)
	binary.LittleEndian.PutUint32(csr[10:capsHeaderLen], FeatureAttestCSR)
	f.Add(csr)
	f.Add(csr[:len(csr)-1])

	f.Fuzz(func(t *testing.T, payload []byte) {
		if len(payload) > int(MaxPayload) {
			// Longer than the protocol can carry; the framer refuses it before
			// a parser sees it, so fuzzing past this tests nothing real.
			return
		}
		ctx := context.Background()

		// Each on its own device, because these parsers are reached one reply
		// at a time and sharing a link would let one call's leftovers feed the
		// next -- which would be testing the harness.
		for _, p := range replyParsers {
			_ = p.call(ctx, fuzzDevice(payload, StatusOK))
		}
		// READ_NET_CONFIG only reaches the block decoder with four 8-byte
		// chunks of the one canned reply; the decoder itself gets every length.
		var nc NetConfig
		_ = nc.UnmarshalBinary(payload)
	})
}
