# ATtiny85

> **Status: REFERENCE** · Last verified: 2026-12-27
>
> The normative contract is [`adding-a-board.md`](adding-a-board.md). This page
> records what the ATtiny85 build (`boards/attiny85/`, `src/hal/avr/hal_uart_soft.c`,
> `src/crypto/none/`) carries, what it leaves out, and why.

**It fits.** `make firmware BOARD=attiny85` builds 5 492 bytes of flash against
the 6 144 `FLASH_BUDGET` and 176 bytes of statics against the 256 `RAM_BUDGET`
(avr-gcc 14.2.0). It fits only as a build that carries no crypto provider
(`BOARD_TIERS := none`, `CRYPTO ?= none`) and with the capabilities below turned
off in `board_profile.h`. What the budgets leave, a quarter of the flash and
half of the SRAM, is
flash for a later feature and SRAM for the stack, which `avr-size` does not
count.

```sh
make firmware BOARD=attiny85     # prints flash and ram against the budget
make board-sweep                 # the descriptor, against this board's own profile
```

## What the profile turns off

| setting | why |
|---|---|
| `CRYPTO=none` | there is nowhere on the part to keep a key; see section 5 |
| `TFW_FEATURE_ATTEST 0`, `TFW_FEATURE_ALIAS_CERT 0` | no key, so no evidence |
| `TFW_FEATURE_I2C 0`, `TFW_FEATURE_SPI 0`, `TFW_FEATURE_ONEWIRE 0` | the part has a USI, not a TWI or SPI; 1-Wire shares their file |
| `TFW_FEATURE_PWM 0` | every compare unit is spent; see section 3 |
| `TFW_FEATURE_TONE 0` | the part has no Timer2 |
| `TFW_MAX_PAYLOAD 32u`, `TFW_SCHED_SLOTS 4u`, `TFW_UART_RX_RING 16u`, `TFW_UART_TX_RING 16u` | the statics must fit 256 bytes of SRAM and leave the rest for the stack |

SRAM, not flash, is the binding constraint on this part.
`test_the_sizing_deviations_are_the_ones_the_ram_budget_assumes` in
`test/unit/test_board_attiny85.c` holds the sizing to these values.

## What survived, and what a host is told

`CAPS` reports the compiled feature bitmap, so every row below is something a
host learns before it tries.

| | | |
|---|---|---|
| GPIO | **yes** | six pins, one port (`TFW_PIN_COUNT 6u`, `TFW_PORT_COUNT 1u`) |
| ADC | **yes** | three usable channels: ADC1, ADC2, ADC3; ADC0 is on the reset pin |
| scheduler | **yes** | 4 slots |
| pulse in / capture | **yes** | the DHT22 and HC-SR04 primitive, unchanged |
| EEPROM | **yes** | 512 bytes (`TFW_EEPROM_SIZE`) |
| PWM | no | every compare unit is spent; see below |
| tone | no | the part has no Timer2 |
| I2C, SPI | no | the part has a USI, which is neither |
| 1-Wire | no | **and this one is our fault, not the part's** |
| attestation | no | there is nowhere on this part to keep a key |
| crypto tier | `TFW_CRYPTO_NONE` | tier 0, empty algorithm bitmap |

Payload is **32 bytes**, not 64. `TFW_MAX_PAYLOAD` is reported in `CAPS`, so a
host sizes its `EEPROM_WRITE` and `PING` from the device's answer rather than
from a constant. A host that hard-codes 64 gets no answer here: the framer
refuses the length byte before there is a sequence number to answer, and only
the format-error counter in `SYS_INFO` shows it (`src/proto/transport.c`).

## Where the part breaks an assumption the mega boards share

### 1. There is no USART

Not a second one, not one that is spelled differently — none. Every other AVR
board pastes its register names from `TFW_UART_N` in
`src/hal/avr/avr_usart_regs.h`.

`src/hal/avr/hal_uart_soft.c` implements the same four HAL functions with a
timer and two interrupts. It is selected by file selection off `TFW_UART_SOFT 1`
in the profile, so one implementation or the other is linked and never both.

**One timer serves both directions**, which is what makes it fit: Timer1
free-runs in CTC with `OCR1C` as TOP and a period of exactly one bit. `OCR1A` is
the transmitter's clock, whose phase does not matter. `OCR1B` is the receiver's,
whose phase does — so the pin-change ISR that sees the start edge sets
`OCR1B = TCNT1 + half a bit`, and every compare after that is one bit later by
construction. A design that restarted the timer on each start bit would have to
stop the transmitter to do it.

### 2. 115200 is not reachable, and 19200 is the honest answer

At 8 MHz a bit at 115200 is **69 CPU cycles**. An ISR entry, a sample and a
return do not fit in 69 cycles with the millisecond tick also running, so 115200
here is not a tight link — it is a link that does not work.

**The baud is 19200 (`TFW_UART_BAUD`) and the bit-time error is −0.160%.**
Timer1 at CK/2 (`TFW_UART_SOFT_CS 2u`) runs at 4 MHz; a bit wants 208.333 ticks
and gets 208, so the bit time is 52.000 µs against 52.0833 µs nominal.
`test_the_soft_uarts_bit_time_error_is_the_documented_one` in
`test/unit/test_board_attiny85.c` recomputes the figure from the same three
numbers the firmware derives its timer from, and `hal_uart_soft.c` asserts the
bound at compile time, so a board that changes `F_CPU` finds out at build time
rather than on a scope.

The full error budget, against a ±50% sampling window, at the middle of the stop
bit (9.5 bit times from the start edge):

| | worst case | note |
|---|---:|---|
| divisor | 1.5% of a bit | −0.160% × 9.5 |
| internal RC oscillator | **95% of a bit** | ±10% × 9.5: the factory-calibrated RC over voltage and temperature; ±2% holds only at the calibration point |
| ISR jitter | ~10% of a bit | the tick ISR or the TX ISR delaying a sample, ~40 cycles |
| | **~105%** | |

**The oscillator dominates, and it is baud-independent.** At ±10% this link
does not work, at any baud: an 8N1 frame has about a 5% end-to-end clock budget
by the stop-bit sample, and the error is relative, so lowering the rate does not
shrink it. A part anywhere near the tolerance limit will not communicate, which
is why `TFW_UART_SOFT_UNCALIBRATED` marks this profile bench-only
(`boards/attiny85/board_profile.h`). The baud is chosen against the *jitter*
term, which does scale: at 38400 it doubles. A board with a crystal has no
oscillator term and can raise this; a board on the internal RC should not.

### 3. Timer1 is not a mega timer, and it is spent anyway

`tfw_hal_pwm_write` sets `WGM00` and a COM bit in `TCCRnA`. This part's Timer1
control register is `TCCR1`, whose bit 0 is `CS10` and which needs `PWM1A`
rather than a waveform-mode bit — so a PWM descriptor pointing at it would
compile, link, start the timer at clk/1 and connect nothing.

It is moot in this build: Timer0 is the millisecond tick and Timer1 is the UART's
bit clock, so **every output-compare unit on the part is already doing something
the firmware cannot do without.** The four pins that have one are marked
`TFW_PWM_RSVD` rather than `TFW_PWM_NONE`, so a host is told the fix is a
different build rather than a different pin — and on this part there is no other
pin, which is exactly the case that distinction exists for.

### 4. The ADC reference encoding is inverted

On every mega part `REFS1:REFS0 = 01` selects AVcc and `00` selects the external
AREF pin. On the ATtiny25/45/85 the field is three bits and the assignments are
not an extension of the mega's — they are different:

```
000  Vcc          001  external AREF
010  internal 1.1V     110/111  internal 2.56V
```

So **the mega's "AVcc" pattern is the tiny's "external AREF".** A board that
pasted the mega encoding would report that it is measuring against Vcc while
measuring against whatever is on PB0 — a reading that is stable, plausible and
wrong, and one that no host test could ever see. `src/hal/avr/hal_adc.c`
selects on `REFS2`, beside the `MUX5` conditional, which is the same class of
fact about the same peripheral. The board profile asserts `REFS2 == 4`, so a
part that took that arm without having the encoding fails to build.
[`adding-a-board.md`](adding-a-board.md) lists it under "Part facts the HAL
owns".

### 5. There is no boot section, so there is no key store

The ATtiny85 has no boot-loader section, no `BOOTRST` and no boot lock bits.
Three consequences, and none of them is about size:

- **tfw-boot cannot exist here.** `boards/attiny85/profile.mk` states no
  `BOOT_SECTION`, and `BOOT_SUPPORTED` in `mk/boot.mk` does not name the board.
- **The software crypto tier would be a lie.** That tier's definition is "the
  identity key lives in flash behind lock bits", and there is nowhere here to put
  one. An image carrying it would report `TFW_CRYPTO_SOFTWARE` to a host deciding
  what the device's evidence is worth.
- **The element tier is impossible too** — an ATECC608A is an I2C device on a
  part with no I2C.

`TFW_CRYPTO_NONE` is in `tfw_crypto_tier_t` (`include/tfw/types.h`), described
there as "no provider: unattested". `src/crypto/none/provider.c` is the
implementation of it. `CAPS` reports tier 0 and an empty algorithm bitmap,
`ATTEST` is not in the command table at all, and there is no path by which a
device on this tier produces something that could be mistaken for evidence.

## The tick's interrupt mask

`tfw_hal_tick_init` ORs `_BV(OCIE0A)` into the timer interrupt mask
(`TFW_TICK_TIMSK` in `src/hal/avr/hal_tick.c`) rather than assigning it. This
part has one mask register for both timers: `TIMSK` also carries `OCIE1A` and
`OCIE1B`, which here are the software UART's bit clock. An assignment would make
the UART work only while `main()` calls `tfw_hal_tick_init` before
`tfw_hal_uart_init`. The register reads zero at reset, so the OR has the same
effect on every part.

## The one capability lost for a reason that is ours

**1-Wire.** It is bit-banged on an ordinary GPIO and would work on this part
unchanged. It is off because it shares a translation unit — `src/hal/avr/hal_bus.c`
— with the TWI and SPI drivers, and the gate is whole-file selection. The file
does not compile here, so all three go.

Splitting `hal_bus.c` into its three drivers is the change that would give it
back. Measure 1-Wire's size on this part against the flash headroom before doing
that work: it may not fit even after the split.

`CAPS` reports 1-Wire absent, which is the truth about this build even
though it is not the truth about the part.

## What this board is for

A peripheral behind something that can attest, not a device that attests. It
answers `CAPS`, `PING`, `RESET`, `SYS_INFO`, the GPIO commands, `ANALOG_READ` and
`ADC_REF` (the external reference is `TFW_ERR_UNSUPPORTED`: AREF is the UART's
receive pin), the three timer commands, `PULSE_IN`/`PULSE_CAPTURE` and the two
EEPROM commands (a write below `0x140` is refused with
`TFW_ERR_PROTECTED_REGION`, though this part has no tfw-boot), over a
software serial link at 19200 baud. For 6 pins and 8 KB that is the whole useful
surface of the part.

## Programming it

There is no serial bootloader and there cannot be one. `make flash
BOARD=attiny85` drives `avrdude` with `AVRDUDE_PROG := usbasp`; any ISP works.

Three fuse facts, and the first is the opposite of what one expects:

- **`CKDIV8` does not matter.** A part leaves the factory with it programmed and
  boots at 1 MHz — but `tfw_hal_init` (`src/hal/avr/hal_sys.c`) writes
  `CLKPR = 0`, which undoes the fuse in software before `tfw_hal_uart_init`
  programs the bit clock.
- **`CKSEL` does.** The profile declares `F_CPU = 8000000`, which is the factory
  default internal RC. A part fused to the 16 MHz PLL instead runs every bit
  twice as fast as the profile believes, and the link says nothing intelligible
  — with no build-time check able to see it, because `F_CPU` is what the build
  was *told*.
- **`RSTDISBL` should stay unprogrammed.** Pin 5 is `/RESET`; programming
  `RSTDISBL` makes it an ordinary pin and ends ISP programming. The descriptor
  marks it `TFW_PIN_RESERVED` and does not advertise it as digital.

## What is not verified

**The bit timing has never been run.** `make ci`'s cross-implementation suite
talks to `tfwsim`, the firmware built for the host, which uses stdio rather than
either UART implementation; the simavr suite covers the three mega boards. So
the software UART's timing is checked by a compile-time assertion on the divisor
and by the descriptor test's recomputation of it, and by nothing that executes
instructions. A simavr target for this board is the gap.
