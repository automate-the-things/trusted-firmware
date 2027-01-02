# Device capabilities: API

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-29
>
> Conflicts with this document are defects. Fix them here first.

One transport exists: the framed serial protocol described in full in
`../wire-protocol/architecture.md` (frame layout, CRC, resync, versioning). This
page covers only the command/payload bodies this feature set puts inside that
frame. `STATUS` in a response is one byte from `include/tfw/status.h`; see
`engineering.md` for which codes each command can return.

All multi-byte fields are little-endian. `tfw_pin_t` is one byte, the number
printed on the board silkscreen — resolved to hardware by the board
descriptor, never sent as a register address.

## Discovery: `CAPS` (`0x00`)

Not owned by this feature (system-wide, `src/caps/sys.c`) but the mechanism
every command below assumes: `CAPS` with no payload returns the feature
bitmap; `CAPS` with a one-byte pin index returns that pin's flags, port/bit,
ADC channel and PWM state. Full layout: `../wire-protocol/api.md#discovery-caps-0x00`.

## GPIO

| command | id | min/max payload |
|---|---|---|
| `PIN_MODE` | `0x10` | 2 / 2 |
| `DIGITAL_READ` | `0x11` | 1 / 1 |
| `DIGITAL_WRITE` | `0x12` | 2 / 2 |

```
PIN_MODE      req  pin:u8  mode:u8(0=in,1=out,2=pullup)      resp  (none)
DIGITAL_READ  req  pin:u8                                    resp  level:u8
DIGITAL_WRITE req  pin:u8  level:u8(0|1)                      resp  (none)
```

`PIN_MODE` and `DIGITAL_WRITE` answer `TFW_ERR_RESERVED_PIN` on a reserved or
in-use pin, and on one SPI or I2C holds ([Buses](#buses)). `DIGITAL_READ` works
on all of them.

## Pin scheduler

| command | id | min/max payload |
|---|---|---|
| `TIMER_SET` | `0x14` | 6 / 6 |
| `TIMER_CANCEL` | `0x15` | 2 / 2 |
| `TIMER_QUERY` | `0x16` | 1 / 1 |

```
TIMER_SET     req  pin:u8  level:u8(0|1)  ms:u32              resp  slot:u8
TIMER_CANCEL  req  pin:u8  apply_final:u8(0|1)                resp  (none)
TIMER_QUERY   req  pin:u8                                     resp  active:u8  held_level:u8  remaining_ms:u32
```

`ms` must be in `[1, 0x7FFFFFFF]`. `remaining_ms` is clamped to zero for a
deadline that has passed but not yet been swept, or whose revert the HAL
refused.

`TIMER_SET` checks in this order: a reserved or in-use pin, or one SPI or I2C
holds, is `TFW_ERR_RESERVED_PIN`, a pin the board does not have returns the pin lookup's
status, a `level` above 1 or an `ms` outside the bound is `TFW_ERR_RANGE`, and
a new pin while all `TFW_SCHED_SLOTS` slots are held is `TFW_ERR_NO_SLOT`.
Re-arming a pin that already has a timer reuses its slot and replaces its
deadline and level; `slot` is that slot's index. A mode or level write the HAL
refuses returns the HAL's status and arms nothing, so a failed re-arm keeps the
first deadline. On a pin under PWM or a sounding tone, `TIMER_SET` disconnects it
first, so the pin follows the held level and the revert. A disconnect the HAL
refuses returns the HAL's status and arms nothing.
`TIMER_CANCEL` with an `apply_final` above 1 is `TFW_ERR_RANGE`, and of a pin
with no timer is `TFW_ERR_NO_SLOT`.
`apply_final` 1 drives the revert level (the complement of the held level);
if the HAL refuses it, the command returns that status and the timer stays
armed. `apply_final` 0 drops the timer and leaves the pin where it is.
`TIMER_QUERY` of a pin with no timer answers `active` 0, `held_level` 0,
`remaining_ms` 0. At the deadline the sweep drives the revert level; a write
the HAL refuses keeps the timer armed and every later sweep retries it, so
until one succeeds `TIMER_QUERY` answers `active` 1, the held level, and
`remaining_ms` 0, for as long as the HAL keeps refusing.

## Analog

| command | id | min/max payload |
|---|---|---|
| `ANALOG_READ` | `0x20` | 1 / 1 |
| `ADC_REF` | `0x21` | 1 / 1 |

```
ANALOG_READ  req  pin:u8                                      resp  raw:u16
ADC_REF      req  ref:u8(0=Vcc,1=external,2=internal)         resp  (none)
```

`raw` is the converter count, unscaled — see `architecture.md` for why.

## PWM and tone

| command | id | min/max payload |
|---|---|---|
| `PWM_WRITE` | `0x22` | 2 / 2 |
| `TONE` | `0x23` | 3 / 3 |
| `NO_TONE` | `0x24` | 0 / 1 |

```
PWM_WRITE  req  pin:u8  duty:u8(0..255)                       resp  (none)
TONE       req  pin:u8  hz:u16                                resp  (none)
NO_TONE    req  (pin ignored if present)                      resp  (none)
```

`duty=0` disconnects the pin from its compare unit rather than driving it
low. An accepted `PWM_WRITE` makes the pin an output at any duty, 0 included. One
with a duty above 0 that the HAL refuses leaves the pin's mode as it was.

`TONE` sounds on the board's single `TFW_TONE_PIN` and is refused on every other
pin. A build without the feature, the ATmega32U4's among them, answers `TONE`
and `NO_TONE` with `TFW_ERR_UNKNOWN_CMD` on any pin. Elsewhere `TONE` checks the
pin first, at any `hz`, in this order:

- A pin number the board does not have is `TFW_ERR_BAD_PIN`.
- A reserved or in-use pin, such as a UART pin, or one SPI or I2C holds
  ([Buses](#buses)), is `TFW_ERR_RESERVED_PIN`. The ATmega328P's tone pin is
  MOSI, so this is its answer too once SPI is on.
- Any other pin that is not the tone pin is `TFW_ERR_UNSUPPORTED`, also while it
  has an armed timer or is under PWM.
- The tone pin with an armed timer or under PWM is `TFW_ERR_BUSY`.

On the ATmega328P and ATmega2560 the tone and two of the PWM pins share Timer2,
and the first to take it keeps it:

- `TONE` answers `TFW_ERR_BUSY` while either Timer2 pin is under PWM. Send
  `PWM_WRITE` with `duty=0` on those pins first.
- `PWM_WRITE` with a duty above 0 on either Timer2 pin answers `TFW_ERR_BUSY`
  while a tone sounds. Send `NO_TONE` first.

A pin has one owner on every board, and these answer `TFW_ERR_BUSY`:

- `PWM_WRITE` at any duty, 0 included, on a pin with an armed timer, and `TONE`
  at any rate on the tone pin with one. After the revert or `TIMER_CANCEL` the
  pin takes them again.
- `TONE` at any rate on the tone pin under PWM. Send `PWM_WRITE` with `duty=0`
  first.
- `PWM_WRITE` at any duty on the pin a tone sounds on. Send `NO_TONE` first.

`NO_TONE` while the tone pin has an armed timer answers `TFW_OK` and leaves the
pin held.

Once SPI or I2C is on, `PWM_WRITE` and `TONE` answer `TFW_ERR_RESERVED_PIN` on
its pins ([Buses](#buses)); a build without `TONE` still answers it with
`TFW_ERR_UNKNOWN_CMD`.

## Pulse

| command | id | min/max payload |
|---|---|---|
| `PULSE_IN` | `0x30` | 6 / 6 |
| `PULSE_CAPTURE` | `0x34` | 7 / 7 |

```
PULSE_IN       req  pin:u8  level:u8(0|1)  timeout_us:u32     resp  width_us:u32
PULSE_CAPTURE  req  pin:u8  start_level:u8(0|1)  max_edges:u8  timeout_us:u32
               resp  n:u8  interval_us:u16 * n
```

`timeout_us` is bounded by `TFW_PULSE_MAX_US` (50000 by default); `max_edges`
by `TFW_CAPTURE_MAX = (TFW_MAX_PAYLOAD - 1) / 2`, the most intervals one reply
can carry. Intervals are raw edge-to-edge microsecond counts; the host
decodes the sensor.

**`0x31`–`0x33`** (`PULSE_COUNT_START`/`READ`/`STOP`) are reserved in
`include/tfw/protocol.h` but have no entry in `src/core/commands.def`, no
capability handler, and no SDK method. A request against them returns
`TFW_ERR_UNKNOWN_CMD`, indistinguishable from an id that was never allocated.

## EEPROM

| command | id | min/max payload |
|---|---|---|
| `EEPROM_READ` | `0x40` | 3 / 3 |
| `EEPROM_WRITE` | `0x41` | 3 / `TFW_MAX_PAYLOAD` |

```
EEPROM_READ   req  addr:u16  len:u8                            resp  data:blob(len)
EEPROM_WRITE  req  addr:u16  data:blob                         resp  (none)
```

`len`/`len(data)` is bounded by `TFW_EEPROM_CHUNK` (8). A write any byte of
which falls in `0x000`-`0x13F` (`TFW_BOOT_EE_LEN`, 320 bytes; on the ATmega2560
and the MPS2 two-slot builds it takes in the swap journal at `0x0E0`-`0x0E9`
and the confirm request at `0x0EA`-`0x134`) is refused
(`TFW_ERR_PROTECTED_REGION`). A read of those bytes passes `tfw_auth_gate`: it
needs an authenticated session on a build that has one
(`TFW_ERR_AUTH_REQUIRED` otherwise). A write any byte of which falls in the
network block, `0x140`-`0x15F` (`TFW_NETCFG_ADDR`, `TFW_NETCFG_LEN`), passes
`tfw_auth_gate` too.

A read with `len` 0 returns `TFW_OK` and an empty `data`; `addr` is still
checked (`TFW_ERR_RANGE` at or past `TFW_EEPROM_SIZE`), and an `addr` below
`TFW_EEPROM_RESERVED_END` still passes `tfw_auth_gate`. A write with no `data`
(a 2-byte payload) is below the 3-byte minimum and is refused at dispatch with
`TFW_ERR_BAD_ARGC`.

## Buses

| command | id | min/max payload |
|---|---|---|
| `I2C_XFER` | `0x50` | 2 / `TFW_MAX_PAYLOAD` |
| `SPI_XFER` | `0x51` | 2 / `TFW_MAX_PAYLOAD` |
| `ONEWIRE_RESET` | `0x52` | 1 / 1 |
| `ONEWIRE_WRITE` | `0x53` | 2 / `TFW_MAX_PAYLOAD` |
| `ONEWIRE_READ` | `0x54` | 2 / 2 |
| `I2C_CONFIG` | `0x55` | 4 / 4 |
| `SPI_CONFIG` | `0x56` | 3 / 3 |

```
I2C_XFER        req  addr7:u8  rlen:u8  wr:blob                resp  rd:blob(rlen)
SPI_XFER        req  cs_pin:u8  wr:blob                        resp  rd:blob(len(wr))
ONEWIRE_RESET   req  pin:u8                                    resp  presence:u8
ONEWIRE_WRITE   req  pin:u8  wr:blob                            resp  (none)
ONEWIRE_READ    req  pin:u8  n:u8                               resp  data:blob(n)
I2C_CONFIG      req  hz:u32                                    resp  (none)
SPI_CONFIG      req  mode:u8(0-3)  clkdiv:u8(0-3)  lsb_first:u8(0|1)  resp  (none)
```

`addr7 == TFW_I2C_RESERVED_ADDR` (`0x60` by default) is refused unconditionally,
and so is the board profile's element address, `TFW_ELEMENT_I2C_ADDR` (`0x36`
on the Nano and Mega, for the ATECC608C (MIKROE-6774 Click board)). A build
that links the OPTIGA Trust M transport refuses its address too, `0x30`
(`tfw_bus_i2c_held`, `src/caps/bus.h`); every other build passes it through.
`cs_pin` flagged `TFW_PIN_RESERVED`/`TFW_PIN_IN_USE` (a TPM's chip-select, or the
UART pins) is refused the same way. SPI is full duplex: the reply is always
the same length as the write. Transfer length on all three buses is bounded
by `TFW_MAX_PAYLOAD - 1`.

`I2C_CONFIG` and `SPI_CONFIG` reconfigure the generic bus's clock (I2C) or
mode/clock-divider/bit-order (SPI). Neither is required before `I2C_XFER` or
`SPI_XFER` work: an `I2C_XFER` with no `I2C_CONFIG` before it switches I2C on at
`TFW_I2C_DEFAULT_HZ` (100 kHz), or at `TFW_ELEMENT_I2C_HZ` (100 kHz by default)
when a secure element answered at boot, and an `SPI_XFER` with no `SPI_CONFIG` before it
switches SPI on with `TFW_SPI_DEFAULT_MODE`/`_CLKDIV`/`_LSB_FIRST` (mode 0,
slowest divider, MSB-first). `hz` outside
`TFW_I2C_HZ_MIN..TFW_I2C_HZ_MAX` (1 kHz..400 kHz), or
`mode`/`clkdiv` above 3, or `lsb_first` above 1, is `TFW_ERR_RANGE`.

An image with an external store on the SPI bus switches SPI on at startup, so
the three pins below are held from boot. On every other image SPI is off after
boot and its pins are free for GPIO until the first `SPI_CONFIG` or `SPI_XFER`
the device accepts. An image with an Ethernet controller on the bus and no
external store also switches SPI on when the controller's driver first starts,
which is only after a valid network configuration loads. Once on, SPI holds
MOSI, SCK and SS until reset. The Ethernet controller and the store set their
own mode and clock; an `SPI_XFER` still runs with the host's last `SPI_CONFIG`,
or with the defaults when there was none.

The pins:

| board | MOSI | SCK | SS |
|---|---:|---:|---:|
| ATmega328P | 11 | 13 | 10 |
| ATmega2560 | 51 | 52 | 53 |
| ATmega32U4 | 16 | 15 | 17 |

- On a held pin, `PIN_MODE`, `DIGITAL_WRITE`, `TIMER_SET`, `PWM_WRITE`, `TONE`,
  `ONEWIRE_RESET`, `ONEWIRE_WRITE` and `ONEWIRE_READ` answer
  `TFW_ERR_RESERVED_PIN`. `DIGITAL_READ` still works. The ATmega32U4 has no
  `TONE` and answers it with `TFW_ERR_UNKNOWN_CMD`.
- While an armed timer, PWM or a tone is on one of the three, the first SPI
  command answers `TFW_ERR_BUSY`, and SPI stays off. Let the timer revert or
  send `TIMER_CANCEL`, `PWM_WRITE` with `duty=0` or `NO_TONE`, then send it
  again.
- `cs_pin` may be SS. MOSI or SCK as `cs_pin` is `TFW_ERR_PROTECTED_REGION`.
- A command refused for its arguments takes no pin.

The other boards name no SPI pins, so SPI reserves none there.

I2C is off after boot too, and its pins are free for GPIO until the first
`I2C_CONFIG` or `I2C_XFER` the device accepts. Once on, it holds SDA and SCL
until reset, also when no device answered that transfer. The pins:

| board | SDA | SCL |
|---|---:|---:|
| ATmega328P | 18 | 19 |
| ATmega2560 | 20 | 21 |
| ATmega32U4 | 2 | 3 |

- On a held pin, `PIN_MODE`, `DIGITAL_WRITE`, `TIMER_SET`, `PWM_WRITE`, `TONE`,
  `ONEWIRE_RESET`, `ONEWIRE_WRITE` and `ONEWIRE_READ` answer
  `TFW_ERR_RESERVED_PIN`. `DIGITAL_READ` still works. The ATmega32U4 has no
  `TONE` and answers it with `TFW_ERR_UNKNOWN_CMD`.
- While an armed timer or PWM is on SDA or SCL, the first I2C command answers
  `TFW_ERR_BUSY`, and I2C stays off. Let the timer revert or send
  `TIMER_CANCEL` or `PWM_WRITE` with `duty=0`, then send it again.
- Either pin as `cs_pin` is `TFW_ERR_PROTECTED_REGION`.
- A command refused for its address, its length or its rate takes no pin.

The other boards name no I2C pins, so I2C reserves none there. A secure
element's driver uses the bus without taking the pins from GPIO.

On a build whose crypto tier is the secure element (`CryptoTier ==
CryptoSecureElement` in `CAPS`), `I2C_CONFIG` refuses EVERY request with
`TFW_ERR_PROTECTED_REGION`, checked before the range above -- the element's
wake pulse needs this same TWI peripheral at or below 100 kHz, and a rate
accepted here would be silently undone the next time any crypto operation
ran. `SPI_CONFIG` carries no such restriction on any tier.
