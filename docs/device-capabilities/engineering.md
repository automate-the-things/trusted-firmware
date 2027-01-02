# Device capabilities: engineering

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-29
>
> Conflicts with this document are defects. Fix them here first.

## Exported surface

Every function below is declared in the header named and takes/returns
`tfw_status_t` (`include/tfw/status.h`) unless noted. `r`/`w` are the reader and
writer over the frame payload (`include/tfw/reader.h`, `include/tfw/writer.h`).

| header | handler | does |
|---|---|---|
| `src/caps/gpio.h` | `tfw_gpio_cmd_mode`, `tfw_gpio_cmd_read`, `tfw_gpio_cmd_write`; `tfw_gpio_resolve` | direction, level in, level out; the pin lookup every command that drives a pin shares |
| `src/caps/sched.h` | `tfw_sched_cmd_set`, `_cancel`, `_query`; `tfw_sched_init`, `tfw_sched_poll`, `tfw_sched_active`, `tfw_sched_holds` | arm/cancel/query a timed pin; `poll` runs from the main loop; `holds` is whether a pin has an armed timer |
| `src/caps/analog.h` | `tfw_analog_cmd_read`, `tfw_analog_cmd_set_ref` | raw ADC count, reference select |
| `src/caps/pwm.h` | `tfw_pwm_cmd_write`; `tfw_pwm_holds`, `tfw_tone_holds`, `tfw_pwm_release`, `tfw_tone_release` | duty cycle; whether PWM or a tone drives a pin, and the stop a timed hold uses to take it |
| `src/caps/tone.h` | `tfw_tone_cmd_start`, `tfw_tone_cmd_stop` | start and stop a tone; tone lives in its own `.c` for file-selection gating |
| `src/caps/pulse.h` | `tfw_pulse_cmd_in`, `tfw_pulse_cmd_capture` | one pulse width; edge-interval capture |
| `src/caps/storage.h` | `tfw_storage_cmd_read`, `tfw_storage_cmd_write` | EEPROM read/write |
| `src/caps/bus.h` | `tfw_i2c_cmd_xfer`, `tfw_i2c_cmd_config`, `tfw_spi_cmd_xfer`, `tfw_spi_cmd_config`, `tfw_ow_cmd_reset`, `_write`, `_read`; `tfw_bus_init`; `tfw_bus_i2c_take`, `tfw_bus_i2c_holds`, `tfw_bus_spi_take`, `tfw_bus_spi_holds` | I2C, SPI, 1-Wire; `tfw_bus_init` leaves both buses off, called once from `main.c`; the first use of a bus and the pins it holds |
| `include/tfw/board.h` | `tfw_board_pin`, `tfw_board_adc_channel`, `tfw_board_pwm`, `tfw_board_pin_page`, `tfw_board_pin_pwm_state`, `tfw_board_pin_flags`, `tfw_board_pin_count`, `tfw_board_name` | resolve a logical pin; consulted by every handler above before touching hardware |
| `include/tfw/hal.h` | `tfw_hal_gpio_*`, `tfw_hal_adc_*`, `tfw_hal_pwm_*`, `tfw_hal_tone_*`, `tfw_hal_pulse_*`, `tfw_hal_eeprom_*`, `tfw_hal_i2c_init`, `tfw_hal_i2c_xfer`, `tfw_hal_spi_init`, `tfw_hal_spi_xfer`, `tfw_hal_ow_*` | one implementation linked per image: `src/hal/avr/*.c` for the device, `test/mock/hal_mock.c` for the host |

Go SDK (`sdk/go/commands.go`) mirrors this 1:1 as `(*Device)` methods —
`SetPinMode`, `DigitalRead`/`Write`, `TimerSet`/`Cancel`/`Query`,
`AnalogRead`, `SetADCReference`, `PWMWrite`, `Tone`/`NoTone`, `PulseIn`,
`PulseCapture`, `EEPROMRead`/`Write`, `I2CTransfer`, `SetI2CClock`,
`SPITransfer`, `ConfigureSPI`, `OneWireReset`/`Write`/`Read`.

## Invariants

- **A pin the firmware is using for itself refuses driving, not reading.**
  `resolve_writable()` in `gpio.c` checks `TFW_PIN_RESERVED | TFW_PIN_IN_USE`;
  `tfw_gpio_cmd_read` does not, because observing the UART line is harmless
  and a blanket refusal would make wiring problems harder to diagnose.
- **The scheduler has one writer.** Only `tfw_sched_poll()`, called from the
  main loop, mutates `g_slots`; the tick ISR only increments a counter. No
  `volatile`, no lock, and `test_sched.c` drives the 49.7-day wrap
  deterministically by setting `tfw_hal_millis()` rather than waiting for it.
- **Re-arming a pin extends its timer rather than consuming a second slot.**
  A host that reissues `TIMER_SET` — routine for a periodic controller —
  does not exhaust `TFW_SCHED_SLOTS`.
- **The pin timer stays in firmware.** A pin told to hold a level for ten
  minutes must revert after ten minutes whether or not the host is still there.
  If the host owned the timer, a crashed host, a pulled cable or a rebooted
  gateway would leave the pin latched. The scheduler runs from the millisecond
  tick with no host involvement.
- **A scheduled duration above `TFW_SCHED_MAX_MS` (`0x7FFFFFFF`) is refused at
  arm time**, not discovered later as a pin that never reverts.
- **PWM duty zero disconnects the pin from its compare unit**, rather than
  holding it low through the timer, which would silently break
  `DIGITAL_WRITE` on that pin afterwards.
- **On the AVR boards `PWM_WRITE` starts its timer's clock**, at clk/64 in
  phase-correct 8-bit mode. From those registers the rate is F_CPU / (64 x 510),
  490 Hz at 16 MHz by calculation; no test times the pin. The clock keeps
  running after duty zero. Timer0, the system tick's, drives no PWM pin and is
  not written.
- **A `PWM_WRITE` with a duty above 0 that the HAL refuses leaves the pin's mode
  as it was.** The HAL is asked before the pin is made an output, so an input
  is still an input after the error.
- **One feature drives a pin at a time, on every board.** A connected compare
  unit drives its pin whatever the output latch holds, so a hold under PWM or a
  tone would neither hold nor revert. The hold wins, because it is the part that
  must happen with no host there:

  | drives the pin now | `TIMER_SET` | `PWM_WRITE` | `TONE` |
  |---|---|---|---|
  | a timed hold | re-arms | `TFW_ERR_BUSY`, any duty | `TFW_ERR_BUSY`, any rate |
  | PWM | disconnects PWM, then holds | new duty | `TFW_ERR_BUSY`, any rate |
  | a tone | stops the tone, then holds | `TFW_ERR_BUSY`, any duty | new rate |

  `NO_TONE` while the tone pin has an armed timer answers `TFW_OK` and calls no
  HAL function. The revert, or `TIMER_CANCEL`, frees the pin. `sched.c`,
  `pwm.c` and `tone.c` each keep the record of their own pins and ask the other
  two; a stop is called only for a pin so recorded, because on some HALs it
  drives the pin low and can fail. An image without PWM or tone links
  `pwm_none.c` or `tone_none.c`, which hold no pin.
- **SPI holds MOSI, SCK and SS from its first use until reset.** It is off after
  boot, and until then its pins are ordinary pins. The first `SPI_CONFIG` or
  `SPI_XFER` the device accepts switches it on and takes the three pins the board
  profile names (`TFW_SPI_PIN_MOSI`, `_SCK`, `_SS`). From then on `PIN_MODE`,
  `DIGITAL_WRITE`, `TIMER_SET`, `PWM_WRITE`, `TONE` and the 1-Wire commands
  answer `TFW_ERR_RESERVED_PIN` on them, and `DIGITAL_READ` still works. A
  command refused for its arguments takes nothing. While a timed hold, PWM or a
  tone is on one of the three, the first SPI command answers `TFW_ERR_BUSY` and
  SPI stays off, so a hold is never cut short. `bus.c` keeps the record and
  `tfw_gpio_resolve` asks it. A driver on the same bus, the Ethernet
  controller's or the external store's, takes the pins at its start through
  `tfw_bus_spi_take`. The ATmega328P, ATmega2560 and ATmega32U4 profiles name
  their pins; a board that names none holds none. An image without the bus
  commands links `bus_none.c`, which holds no pin.
- **I2C holds SDA and SCL from its first command until reset**, on the terms
  above. It is off after boot, and the first `I2C_CONFIG` or `I2C_XFER` the
  device accepts switches it on and takes the two pins the board profile names
  (`TFW_I2C_PIN_SDA`, `_SCL`). A transfer nobody answers was accepted, and keeps
  them. From then on `PIN_MODE`, `DIGITAL_WRITE`, `TIMER_SET`, `PWM_WRITE`, `TONE`
  and the 1-Wire commands answer `TFW_ERR_RESERVED_PIN` on them, and `DIGITAL_READ`
  still works. While a timed hold or PWM is on SDA or SCL the first I2C command
  answers `TFW_ERR_BUSY`, and a refused command takes nothing. The ATmega328P,
  ATmega2560 and ATmega32U4 profiles name their pins; a board that names none
  holds none. The record is of the host's commands: a secure element's driver
  switches the peripheral on in `tfw_crypto_init()` and takes no pin in
  `bus.c`.
- **Timer2 on the ATmega328P and ATmega2560 is first come between PWM and
  tone.** `TONE` answers `TFW_ERR_BUSY` while either Timer2 pin is under PWM,
  and `PWM_WRITE` with a duty above 0 on either Timer2 pin answers
  `TFW_ERR_BUSY` while a tone sounds. The refused call writes no timer
  register, so the first owner keeps running. Duty 0 on the pins under PWM, or
  `NO_TONE`, frees the timer.
- **`TFW_PWM_RSVD` and `TFW_PWM_NONE` are different refusals**, both folded to
  `TFW_ERR_UNSUPPORTED` by `tfw_board_pwm()`; the distinguishing byte lives only
  in the `CAPS` pin page, because a host that cannot tell them apart moves a
  load to a different pin when the correct fix is a different build.
- **`TONE` is refused on every pin except `TFW_TONE_PIN`.** One timer, one
  output-compare pin; there is no bit-banged fallback. `tfw_gpio_resolve` runs
  before the comparison with `TFW_TONE_PIN`, so a pin number outside the table
  answers what `tfw_board_pin` answers, a reserved pin or one SPI or I2C holds
  answers `TFW_ERR_RESERVED_PIN`, and only an ordinary pin answers
  `TFW_ERR_UNSUPPORTED`.
- **An EEPROM write must clear the reserved region for its *entire* span,
  not just its start address.** The region is `0x000`-`0x13F`, which on the
  ATmega2560 and the MPS2 two-slot builds takes in the swap journal at
  `0x0E0`-`0x0E9` and the confirm request at `0x0EA`-`0x134`. A write beginning at
  `0x13C` for 8 bytes is refused whole, not written in part. The bound is
  `TFW_BOOT_EE_LEN` (`0x140`, 320 bytes).
- **A write that touches the network block (`0x140`-`0x15F`,
  `TFW_NETCFG_ADDR`, `TFW_NETCFG_LEN`) passes `tfw_auth_gate`**, checked over
  the whole span as above; it is a no-op on a build without an auth session.
- **EEPROM writes are chunked to `TFW_EEPROM_CHUNK` (8) bytes**; a byte commit
  is ~3.4 ms, so a 64-byte write would hold the main loop 220 ms — long
  enough to miss a scheduled deadline.
- **The I2C reserved address is refused unconditionally**, fitted or not: a
  build that allowed it when no element was present would allow it the
  moment one was added.
- **An SPI transfer's chip-select is checked against the same
  `TFW_PIN_RESERVED | TFW_PIN_IN_USE` flags as GPIO**, so a TPM's CS or the
  UART pins are refused. MOSI and SCK are refused as well, and SDA and SCL once
  I2C is on, all with `TFW_ERR_PROTECTED_REGION`. SS is a legal chip-select.
- **Pulse and capture are bounded by `TFW_PULSE_MAX_US`** so a single command
  cannot hold the main loop indefinitely; capture is further bounded by
  `TFW_CAPTURE_MAX = (TFW_MAX_PAYLOAD - 1) / 2`, the most intervals one reply
  frame can carry.
- **The ADC is initialised at boot, and I2C and SPI at their first use.**
  `main.c` calls both boot inits with no `#if`: `tfw_hal_adc_init()`
  unconditionally (`analog.c`/`hal_adc.c` compile on every board this family
  builds), and `tfw_bus_init()`, which `mk/firmware.mk` links as either `bus.c`
  (it clears the record of both buses) or `bus_none.c` (a no-op stub) — always
  exactly one, so the call is never a dangling reference. The buses wait because
  switching one on takes its pins from GPIO.
- **Neither bus's wait for its peripheral to finish is unbounded.** `hal_bus.c`
  polls I2C's `TWINT` and SPI's `SPIF` against a spin limit each and returns
  `TFW_ERR_TIMEOUT` rather than looping forever — a stuck bus costs one
  refused command, not the device's ability to answer any other.
- **`I2C_CONFIG`/`SPI_CONFIG` let a host change the defaults**, not make the bus
  usable in the first place: an `I2C_XFER` with no `I2C_CONFIG` before it
  switches I2C on at `TFW_I2C_DEFAULT_HZ`, or at `TFW_ELEMENT_I2C_HZ` when a
  secure element answered at boot, and an `SPI_XFER` with no `SPI_CONFIG`
  before it switches SPI on with `TFW_SPI_DEFAULT_*`.
- **`I2C_CONFIG`'s range check is layered, not single-source.** The capability
  layer's `TFW_I2C_HZ_MIN..MAX` is a board-independent sanity bound; whether a
  given rate inside it is one THIS board's 8-bit `TWBR` can actually produce
  depends on `F_CPU`, which only `hal_bus.c` knows. `tfw_hal_i2c_init()` checks
  its own divisor and returns `TFW_ERR_RANGE` for anything it cannot represent
  — without it, a rate the generic bound allowed but the register could not
  hold silently ran the bus at a different, wrong speed instead of refusing.
- **On an element build, the bus the secure element sits on is
  platform-reserved, and `I2C_CONFIG` refuses every request with
  `TFW_ERR_PROTECTED_REGION` (16), checked before either rate bound**
  (`src/caps/bus.c`, `tfw_i2c_cmd_config`). `tfw_atecc_wake()` needs that
  same TWI peripheral at `TFW_ATECC_I2C_HZ` (100 kHz) for its wake pulse, so a
  host cannot move it. `tfw_atecc_wake()` still re-asserts the rate itself
  before every wake rather than trusting the rate the bus was left at. On a
  software-tier build `I2C_CONFIG` applies the clock as above.
- **SPI init deasserts the hardware `SS` pin before making it an
  output.** `tfw_hal_spi_init()` sets `PORTB`'s `SS` bit high before
  `DDRB`'s, so a real device wired to that pin as its chip-select is never
  observed selected before a host has issued a transfer naming it.

## Error semantics

Codes this layer returns, from `include/tfw/status.h`. Arity errors come from
the dispatcher and CRC errors from the framer.

| status | when |
|---|---|
| `TFW_ERR_BAD_PIN` | pin index does not exist on this board |
| `TFW_ERR_UNSUPPORTED` | pin exists but lacks the capability (no ADC channel, no compare unit, tone on an ordinary pin that is not the tone pin), or the feature was compiled out |
| `TFW_ERR_RESERVED_PIN` | pin is `/RESET` or claimed by this build (UART, soft-UART bit clock); MOSI, SCK or SS once SPI is on; SDA or SCL once I2C is on; also a reserved 1-Wire pin |
| `TFW_ERR_PROTECTED_REGION` | target is platform-reserved: an EEPROM write into `0x000`-`0x13F` (`TFW_BOOT_EE_LEN`), the I2C reserved or element address, the OPTIGA Trust M address on a build that links it, a reserved SPI chip-select, MOSI or SCK as the chip-select, SDA or SCL as the chip-select once I2C is on, or any `I2C_CONFIG` on an element build |
| `TFW_ERR_AUTH_REQUIRED` | an EEPROM read of `0x000`-`0x13F`, or a write into the network block, with no authenticated session, on a build that has one |
| `TFW_ERR_RANGE` | value outside the permitted interval — mode/level out of range, duration outside `[1, TFW_SCHED_MAX_MS]`, EEPROM span outside the part or over `TFW_EEPROM_CHUNK` |
| `TFW_ERR_NO_SLOT` | scheduler table full, or `TIMER_CANCEL` on a pin with no timer |
| `TFW_ERR_BAD_ARGC` | payload length outside the command's `commands.def` bounds (`tfw_dispatch`) |
| `TFW_ERR_TIMEOUT` | `PULSE_IN`/`PULSE_CAPTURE` saw no qualifying edge, or an I2C/SPI/1-Wire transaction timed out |
| `TFW_ERR_NACK` | I2C address or data NACK |
| `TFW_ERR_BUSY` | peripheral already in use; `PWM_WRITE` or `TONE` on a pin with an armed timer; `TONE` on a pin under PWM, or `PWM_WRITE` on the pin a tone sounds on; the first `SPI_CONFIG` or `SPI_XFER` while an armed timer, PWM or a tone is on MOSI, SCK or SS; the first `I2C_CONFIG` or `I2C_XFER` while an armed timer or PWM is on SDA or SCL; on the ATmega328P and ATmega2560, `TONE` while a Timer2 pin is under PWM, or `PWM_WRITE` with a duty above 0 on a Timer2 pin while a tone sounds |

A HAL error is returned as the HAL gave it, with no reply bytes. `TIMER_SET`
that cannot drive its pin, or cannot disconnect the PWM or tone that drives it,
arms nothing, and a re-arm that cannot keeps the running timer's deadline. `TIMER_CANCEL` with `apply_final` that cannot drive
the final level returns that error and leaves the timer armed, so the pin
still reverts at its deadline (`test/unit/test_caps_faults.c`). `PWM_WRITE`
that connected the compare unit but cannot make its pin an output returns that
error with the unit disconnected (`test/unit/test_caps_mutate.c`).

## Configuration

All defaults live once in `include/tfw/config.h`, each wrapped in `#ifndef` so
a board profile states only its deviations; resolution order is
`-D` on the command line, then `boards/<board>/board_profile.h`, then this
file.

| knob | default | governs |
|---|---:|---|
| `TFW_SCHED_SLOTS` | 8 | scheduler table depth |
| `TFW_SCHED_MAX_MS` | `0x7FFFFFFF` | longest timer the sweep can arm |
| `TFW_MAX_PAYLOAD` | 64 | frame buffer size; bounds `TFW_CAPTURE_MAX` and the bus transfer ceiling |
| `TFW_EEPROM_SIZE` | 1024 | per-board EEPROM extent; overridden per board |
| `TFW_I2C_RESERVED_ADDR` | `0x60` | the address hosts were told is the element's, refused by `I2C_XFER` |
| `TFW_ELEMENT_I2C_ADDR` | `0x60`; `0x36` in the Nano and Mega profiles | the element's address, used by the driver and refused by `I2C_XFER` |
| `TFW_ELEMENT_I2C_HZ` | 100000 | the element's bus speed; the driver asserts it is at most 100 kHz for the wake pulse |
| `TFW_I2C_DEFAULT_HZ` | 100000 | I2C's clock when an `I2C_XFER` switches it on; `TFW_ELEMENT_I2C_HZ` instead when a secure element answered at boot |
| `TFW_I2C_HZ_MIN` / `_MAX` | 1000 / 400000 | `I2C_CONFIG`'s accepted interval, capped at Fast-mode |
| `TFW_I2C_PIN_SDA` / `_SCL` | `0xFF`, no pin; set in the ATmega328P, ATmega2560 and ATmega32U4 profiles | the pins I2C holds once it is on |
| `TFW_SPI_DEFAULT_MODE` / `_CLKDIV` / `_LSB_FIRST` | 0 / 3 / 0 | SPI's mode, divider and bit order when an `SPI_XFER` or a driver's start switches it on |
| `TFW_SPI_PIN_MOSI` / `_SCK` / `_SS` | `0xFF`, no pin; set in the ATmega328P, ATmega2560 and ATmega32U4 profiles | the pins SPI holds once it is on |
| `TFW_PULSE_MAX_US` | 50000 | ceiling on `PULSE_IN`/`PULSE_CAPTURE` timeout |
| `TFW_ADC_COUNT` | 8 | HAL's ADC channel range check, per board |
| `TFW_FEATURE_GPIO/SCHED/ANALOG/PWM/TONE/PULSE/EEPROM/I2C/SPI/ONEWIRE` | 1 | file-selection gates; 0 drops the translation unit, not a branch |

## Requirements on main

The `device-capabilities` row of `../SPEC.md`, one requirement per line, with
the file that meets it and the host test that holds it.

| requirement | state | file | test |
|---|---|---|---|
| GPIO as wire commands | met | `src/caps/gpio.c` | `test_gpio.c` `test_writing_a_pin_sets_the_right_bit_of_the_right_port`, `test_the_uart_pins_cannot_be_driven` |
| the pin scheduler as wire commands | met | `src/caps/sched.c` | `test_sched.c` `test_a_deadline_across_the_millisecond_wrap_is_honoured`, `test_a_reserved_pin_cannot_be_scheduled` |
| analog read | met | `src/caps/analog.c` | `test_analog.c` `test_reading_an_analog_pin_uses_the_right_channel` |
| PWM | met | `src/caps/pwm.c` | `test_pwm.c` `test_a_duty_of_zero_disconnects_rather_than_holding_low`, `test_a_pwm_write_the_hal_refuses_leaves_the_pin_mode` |
| tone | met | `src/caps/tone.c` | `test_pwm.c` `test_tone_starts_and_stops`, `test_tone_on_a_reserved_pin_that_is_not_the_tone_pin_is_reserved`, `test_tone_on_an_ordinary_pin_that_is_not_the_tone_pin_is_unsupported` |
| pulse | met | `src/caps/pulse.c` | `test_pulse.c` `test_pulse_in_returns_the_measured_width`, `test_capture_returns_the_intervals_a_host_turns_into_bits` |
| EEPROM | met | `src/caps/storage.c` | `test_storage.c` `test_a_round_trip_through_the_user_area` |
| I²C, SPI and 1-Wire | met | `src/caps/bus.c` | `test_bus.c` `test_an_i2c_transfer_reaches_the_addressed_device`, `test_an_spi_transfer_is_full_duplex`, `test_a_onewire_sensor_exchange_needs_no_sensor_code_in_firmware` |
| SPI holds MOSI, SCK and SS from its first use until reset | met | `src/caps/bus.c` `tfw_bus_spi_take`; `src/caps/gpio.c` `tfw_gpio_resolve` | `test_bus.c` `test_the_first_spi_command_switches_spi_on_with_the_defaults`, `test_spi_does_not_take_a_pin_under_a_hold_pwm_or_tone`, `test_timer_pwm_tone_and_onewire_on_an_spi_pin_are_reserved`, `test_an_spi_driver_takes_the_pins_at_its_start`, `test_an_spi_driver_that_finds_a_pin_held_drives_none`, `test_a_transfer_after_a_driver_runs_with_the_hosts_spi_config`, `test_a_boot_forgets_who_held_the_bus_and_its_settings`; `sdk/go/spi_boot_tfwsim_test.go`; `test_gpio.c` `test_pin_mode_and_digital_write_on_an_spi_pin_are_reserved` |
| I2C holds SDA and SCL from its first command until reset | met | `src/caps/bus.c` `tfw_bus_i2c_take`; `src/caps/gpio.c` `tfw_gpio_resolve` | `test_i2c_pins.c` `test_the_first_i2c_xfer_switches_i2c_on_at_the_default_rate_and_keeps_the_pins`, `test_pin_mode_digital_write_timer_pwm_and_onewire_on_a_kept_i2c_pin_are_reserved`, `test_an_i2c_command_under_a_hold_on_sda_or_scl_is_busy_and_takes_nothing`, `test_a_refused_i2c_command_takes_no_pin`; `test_i2c_pins_tone.c` `test_tone_on_a_kept_i2c_pin_is_reserved`; each AVR board's `test_the_i2c_pin_numbers_are_the_pins_of_the_twi_bits` |
| every command refuses a payload outside its bounds, and a HAL or bus error reaches the host with no reply bytes | met | `src/core/dispatch.c`, `src/caps/*.c` | `test_caps_faults.c` `test_every_capability_refuses_a_payload_outside_its_bounds` and its bus, EEPROM and gpio fault tests |
| the HAL is substituted at link time, never through a vtable | met, enforced | `include/tfw/hal.h`; `mk/host.mk` links `test/mock/hal_mock.c` in place of `src/hal/<arch>/`; `make lint-no-vtable` (in `make lint`) refuses a function pointer that stands for a HAL function | a `hal.h` function the mock lacks fails `make host-test`; `make lint-grep-selftest` plants a table and must see the gate fail, and a callback parameter must pass |
| a held pin reverts on time whether or not the host is present | met | `src/caps/sched.c` `tfw_sched_poll`; `src/caps/pwm.c` `tfw_pwm_release`; `src/caps/tone.c` `tfw_tone_release` | `test_sched.c` `test_a_timed_pin_reverts_without_the_host`, `test_a_revert_the_hal_refuses_keeps_the_timer_and_the_next_sweep_retries`, `test_a_hold_on_a_pin_under_pwm_disconnects_it_and_reverts_on_time`, `test_pwm_write_on_an_armed_pin_is_busy_and_the_pin_reverts_on_time`, `test_a_hold_on_the_tone_pin_stops_the_tone_and_reverts_on_time`, `test_tone_on_an_armed_pin_is_busy_and_the_pin_reverts_on_time`; `test_sched_no_pwm_tone.c` `test_a_hold_arms_and_reverts_with_the_stand_ins_linked`; `test_caps_faults.c` `test_a_cancel_that_cannot_apply_the_final_level_keeps_the_timer`, `test_a_failed_rearm_keeps_the_first_deadline` |
| there is no `delay()` | met, enforced | `src/` has only `tfw_hal_delay_us`, for bus bit-banging; `make lint-no-delay` (in `make lint`) refuses `delay()`, `_delay_ms()`, `delayMicroseconds()` and `vTaskDelay()` in `src/`, `boot/`, `boards/` and `include/` | `make lint-grep-selftest` plants each refused call and must see the gate fail; a `_delay_us` call and a comment naming `delay()` must pass |

## Test strategy

Unit tests (`test/unit/test_gpio.c`, `test_sched.c`, `test_analog.c`,
`test_pwm.c`, `test_pulse.c`, `test_storage.c`, `test_bus.c`,
`test_i2c_pins.c`, `test_i2c_pins_tone.c`, `test_caps_faults.c`) run on the host
against `test/mock/hal_mock.c` and drive commands through `tfw_dispatch()`
exactly as the framer would — no serial, no board. `test_i2c_pins.c` is built
three times, against the ATmega328P, ATmega2560 and ATmega32U4 profiles, and
names SDA and SCL by the profile's macros. `test_i2c_pins_tone.c` is built for
the first two, because the ATmega32U4 has no tone.
Time-dependent behaviour
(the scheduler's 49.7-day wrap) is asserted by setting the mock clock
(`tfw_mock_set_millis`, `tfw_mock_advance`) rather than waiting for it. Mock
state is inspected through `tfw_mock_pin_level`, `tfw_mock_pin_is_output`,
`tfw_mock_pwm_duty`, `tfw_mock_pwm_connected`, `tfw_mock_last_i2c_addr`,
`tfw_mock_last_i2c_hz`, `tfw_mock_last_spi_mode`/`_clkdiv`/`_lsb`, and the raw
EEPROM array — each a seam that exists so a test can assert the *effect* on
hardware, not just the return status. `tfw_mock_bus_fails`,
`tfw_mock_gpio_io_fails` and `tfw_mock_eeprom_read_fails` make the HAL answer
an error, so the fault paths are driven through `tfw_dispatch()` too.
`tfw_mock_pwm_pin` names the pin a PWM channel drives and
`tfw_mock_compare_level` sets what a compare unit puts out: while the channel is
connected, or a tone sounds on the pin, that level is the pin's and the latch is
not. The mock cannot model `ADEN`/`SPE`:
it answers a fixed value whether or not a peripheral was ever initialised,
so the simavr suite below is what exercises those bits.

The board descriptor is tested separately: `make board-sweep` compiles each
board's own `test_board_<short>.c` against **that board's own profile**,
because compiling one board's test against another's register set fails on
day one. Ordinary `make host-test` excludes it for that reason.

`make ci`'s cross-implementation suite runs the real firmware, built for the
host as `tfwsim`, so protocol-level behaviour for every capability here is
exercised with zero hardware. See `../host-sdk/architecture.md`.

`test/integration/simavr/harness.c` runs the real `.elf` on a cycle-accurate
ATmega328P emulator, which models `ADEN` and `SPE` where the mock cannot: it
feeds `ADC_IRQ_OUT_TRIGGER` a voltage so `ANALOG_READ` converts something
real, and answers `SPI_IRQ_OUTPUT` with a fixed byte so `SPI_XFER` has
something to read back. After `PWM_WRITE` it reads the Timer1 registers and not
the pin, because no simavr release runs phase-correct 8-bit mode. After an
accepted `I2C_CONFIG` it writes SDA and checks the refusal and that `PORTC` did
not change. Every
exchange is bounded by a fixed cycle count, so a regression that hangs the bus
FAILS the suite rather than blocking it.

## Observability

`CAPS` (no argument) reports the compiled feature bitmap and, with a one-byte
pin index, that pin's flags/port/ADC channel/PWM state — the discovery path
every host uses before calling anything in this folder; full wire layout:
`../wire-protocol/api.md`. `SYS_INFO` reports uptime, free RAM
(`tfw_hal_free_ram`), reset cause, and the framer's sticky `err_crc`/
`err_format` counters, appended after reset cause so a host built before they
existed keeps working unmodified. `tfw_sched_active()` exposes the current
slot count for tests and diagnostics; there is no wire command for it beyond
`TIMER_QUERY` on a specific pin.

**Reset cause and the stock bootloader.** `MCUSR` is cleared by
whatever runs first after reset, and it is not cleared by reset itself — the
flags accumulate otherwise. `src/hal/avr/hal_early.c`'s `.init3` reads and
clears it in BOTH images this project builds, so `tfw-boot` carries its
own observation forward in the CDI handoff (`include/tfw/boot.h`,
`src/core/handoff.c`), and `tfw_hal_reset_cause()` reports that value when a
valid handoff exists. A device flashed with the **stock Arduino
bootloader** has no such handoff: the stock bootloader reads and clears
`MCUSR` before jumping to the application, so by the time this firmware's
own `.init3` runs the register is already zero. `SYS_INFO` then reports
`TFW_RESET_UNKNOWN` after every reset, including a deliberate external one —
not a broken decoder, but the honest answer for a device whose only record
of the reset cause was consumed by code this project does not own. The
value is unrecoverable in that configuration; there is no workaround short
of flashing `tfw-boot`.
