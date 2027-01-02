# Device capabilities: user guide

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-27
>
> Conflicts with this document are defects. Fix them here first.

Examples use `tfwctl`, the reference client (`../host-sdk/architecture.md`,
`cli.md`). Where a Go SDK call is shown, the same command is
also a `tfwctl` verb — see `cli.md#the-rule-this-cli-is-measured-against`.

## Find out what a device can do

```sh
tfwctl <port> caps       # board id, pin count, features, root of trust
tfwctl <port> pin 9      # one pin: port/bit, ADC channel, PWM state
```

Do this once per connection and act on the answer. Two boards can carry the
same MCU and different compiled feature sets — `caps` reports what this
*build* has, not what the silicon could in principle do. The boards are
the directories under `boards/` at the repository root; the board pages in
`../boards/` (`../boards/attiny85.md` among them) and
`../boards/adding-a-board.md` cover their differences, including the ATtiny85's
missing PWM, I2C, SPI and 1-Wire.

## Drive a pin

```sh
tfwctl <port> mode 7 out
tfwctl <port> write 7 1
tfwctl <port> read 2
```

A pin the firmware is using for itself — the UART, or a claimed
soft-peripheral — refuses `mode` and `write` but still allows `read`, so you
can observe a line without risking cutting the one the command arrived on.

## Hold a pin for a duration without babysitting it

```sh
tfwctl <port> timer 7 1 10s     # drive pin 7 high, device reverts it after 10s
tfwctl <port> timer-query 7
tfwctl <port> timer-cancel 7 apply
```

The deadline is owned by the **device**. If the host crashes or the link
drops while a relay is timed on, the device still reverts it —
that is the entire reason this primitive exists rather than a host-side
sleep. Re-issuing `timer` on a pin that already has one extends it instead
of consuming another slot, so a controller that polls and re-arms
continuously does not exhaust the scheduler table.

## Read a sensor

```go
raw, err := dev.AnalogRead(ctx, pin)   // 0..1023 on a 10-bit ADC
```

`raw` is the converter's own count — not a voltage, not a percentage.
Turning it into a percentage or a temperature is host work, because
the calibration depends on the sensor and its wiring, neither of which the
device knows.

## Dim an LED or drive a servo

```go
err := dev.PWMWrite(ctx, pin, 128)   // ~50% duty
err  = dev.PWMWrite(ctx, pin, 0)     // disconnects the pin, does not hold it low
```

Ask `caps`/`pin` first: a pin reporting PWM state 2 has an output-compare
unit that this build already spent on the millisecond tick — no amount of
retrying makes it drivable, a different build is the fix.

## Make a sound

```go
err := dev.Tone(ctx, pin, 440)   // A4
err  = dev.NoTone(ctx, pin)
```

Only one pin per board can do this, the board profile's `TFW_TONE_PIN`;
`caps` reports only whether the build has tone. The ATmega32U4 has no
Timer2, which the tone path drives, so the feature is absent there.

## Time a sensor pulse or capture a bit stream

```go
width, err := dev.PulseIn(ctx, pin, true, 30*time.Millisecond)
edges, err := dev.PulseCapture(ctx, pin, true, 31, 5*time.Millisecond)
```

`PulseIn` measures one pulse — an HC-SR04's echo. `PulseCapture` records a
run of edge-to-edge intervals in microseconds, at most 31 per call
(`TFW_CAPTURE_MAX`), and hands them back raw; a
DHT22 distinguishes a 0-bit from a 1-bit by whether a pulse ran 26 or
70 microseconds, and decoding that belongs to the host, not the firmware.

## Store small amounts of data on the device

```go
err := dev.EEPROMWrite(ctx, 0x180, []byte{1, 2, 3, 4})
data, err := dev.EEPROMRead(ctx, 0x180, 4)
```

`[0x000, 0x140)` is tfw-boot's on every board (`EEPROMReservedEnd`) and
`EEPROM_WRITE` refuses it; the network block sits at `0x140`–`0x15F`, and a
write into it needs an authenticated session on a build that has one, so a
free address starts at `0x160`.

Writes and reads are capped at 8 bytes per call — chunk larger payloads
yourself. Addresses `0x000`-`0x13F` belong to the platform (bootloader hash,
serial, boot counter, operator key, OTA state, and on the ATmega2560 and the MPS2
two-slot builds the swap journal at `0x0E0`-`0x0E9` and the confirm request at
`0x0EA`-`0x134`). A write touching any of those bytes is
refused with `TFW_ERR_PROTECTED_REGION`; a read of them needs an authenticated
session on a build that has one.

## Talk to an I2C, SPI or 1-Wire device

```go
reply, err := dev.I2CTransfer(ctx, 0x40, []byte{0x01}, 2)
reply, err  = dev.SPITransfer(ctx, csPin, []byte{0xAA, 0x00})
present, err := dev.OneWireReset(ctx, pin)
```

Both buses are off after a reset, and each starts at its first command: I2C at
100 kHz, SPI in mode 0 with the slowest divider, MSB-first. From then until
reset I2C holds SDA and SCL, and SPI holds MOSI, SCK and SS: driving one of them
as a pin answers `TFW_ERR_RESERVED_PIN`, and reading it still works. An image
with an Ethernet controller or an external store on the SPI bus may start SPI
before the first command. When a secure element answered at boot, its driver has
used the I2C bus since then, and the first transfer keeps the element's rate,
`TFW_ELEMENT_I2C_HZ` in the board profile (100 kHz by default).
Reconfigure either one if a device's datasheet wants something else. A
secure-element build refuses `SetI2CClock` with `TFW_ERR_PROTECTED_REGION`: the
element's wake pulse needs the bus at 100 kHz or below.

```go
err = dev.SetI2CClock(ctx, 400_000)                              // Fast-mode
err = dev.ConfigureSPI(ctx, tfw.SPIMode3, tfw.SPIClockDiv16, false) // an SD card
```

Address `0x60` on I2C, the board's element address (`0x36` on the Nano and
Mega), `0x30` on a build that links the OPTIGA Trust M driver, and a
chip-select the board has reserved, a TPM's among them, are refused — that
hardware is not reachable through
these generic commands, by design, so a compromised host cannot go around the
device's own root of trust. See `../dice-attestation/architecture.md` for why.

## When something is refused

The device answers with a status byte, not silence. The common ones you will
see from this feature set:

- **"that pin doesn't exist / can't do that"** — `TFW_ERR_BAD_PIN` or
  `TFW_ERR_UNSUPPORTED`; check `pin <n>` first.
- **"that pin is spoken for"** — `TFW_ERR_RESERVED_PIN`; it is the UART or
  another peripheral this build claimed.
- **"that's off-limits"** — `TFW_ERR_PROTECTED_REGION`; the low EEPROM region,
  the element's I2C address, or a reserved chip-select.
- **"try a smaller/larger value"** — `TFW_ERR_RANGE`; durations, lengths and
  timeouts all have a stated ceiling in `api.md`.

Full status list and what each command can return: `engineering.md`.
