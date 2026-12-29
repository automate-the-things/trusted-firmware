# Multi-architecture strategy

> **Status: REFERENCE** · Last verified: 2026-12-27

AVR is implemented. The Cortex-M and ESP32 ports are in progress (§7). Order of
work: [ROADMAP.md](../../ROADMAP.md); each row's status: [SPEC](../SPEC.md).

## 1. Goal

One repository holds every bare-metal target of the trusted platform: one wire
protocol, one Go SDK, one wire-vector set, one simulator. Per-architecture code lives
only behind the HAL, the boot HAL and the board profiles.

Escape hatch: if one architecture's build (ESP-IDF, say) bloats this repository, a thin
consumer repository uses this one's core and owns no protocol logic.

## 2. Portable code

- `src/core`, `src/caps`, `src/proto`
- Crypto providers: `src/crypto/soft`, `src/crypto/atecc608a`, `src/crypto/optiga`,
  `src/crypto/auto`, `src/crypto/none`. The providers in `src/crypto/stm32h5`,
  `src/crypto/mcxn94x` and `src/crypto/ele` each drive one SoC and are not portable.
- Boot policy under `boot/`: image trailer, verify, measure, CDI tiers, OTA session
- The Go SDK (`sdk/go`) and the literal wire vectors (`testdata`)
- The simulator: the firmware compiled for the host against the mock HAL (`test/mock`)

## 3. Where the AVR-specific parts live

Wire changes extend; ids and status codes never renumber.

| Concern | Where it lives | Issue |
|---|---|---|
| Architecture selection | `ARCH` in each `profile.mk`; toolchain and flags in `mk/arch/$(ARCH).mk`; the HAL in `src/hal/$(ARCH)` | [#8](../../../../issues/8) |
| Pin and PWM references | `tfw_pinref_t` and `tfw_pwmref_t` in `src/hal/<arch>/hal_types.h` (the host's is `test/mock/hal_types.h`), opaque to core | [#9](../../../../issues/9) |
| Interrupt enable | `tfw_hal_irq_enable()` (`include/tfw/hal.h`) | [#9](../../../../issues/9) |
| Reset cause | `tfw_hal_reset_cause()` (`include/tfw/hal.h`) returns a neutral cause | [#10](../../../../issues/10) |
| Boot geometry, NVM and timing | the boot HAL, `boot/hal/<arch>/` (`boot/boot_hal.h`) | [#11](../../../../issues/11) |
| CAPS pin descriptor | a whole byte each for port and bit, 6-byte page | [#12](../../../../issues/12) |
| Free RAM | `tfw_hal_free_ram()` returns a u32; SYS_INFO keeps the u16 and appends the exact u32 | [#12](../../../../issues/12) |
| Architecture leaks into portable code | `make lint-arch-leak` (`mk/host.mk`) | [#13](../../../../issues/13) |

## 4. Layout

- Each board's `profile.mk` declares `ARCH`, and a board on a SoC family also
  `SOC`. Boards stay flat under `boards/`.
- `mk/arch/<arch>.mk` holds toolchain and flags.
- `src/hal/<arch>/` and `boot/hal/<arch>/` hold the per-architecture code, with
  each SoC's code in a `<soc>/` directory below them (for example
  `src/hal/cortex-m/imx95/`).
- The HAL is substituted at link time, never through a vtable. A vtable costs RAM and
  keeps every entry live, defeating `--gc-sections`. A function added to the HAL
  header must be implemented by the mock, or `make test` fails to link.
- Features are gated by including or excluding whole `.c` files, not `#if`. The
  places where `#if` is allowed, board data (`boards/*/board_profile.h`) among
  them, are listed in [the reference-part
  ADR](../cortex-m/adr-reference-part-and-emulation.md#context).

## 5. Board-id registry

The board id is one byte (`TFW_BOARD_ID` in `boards/*/board_profile.h`). Ranges:

| Range | Family |
|---|---|
| `0x01`-`0x3F` | AVR |
| `0x40`-`0x7F` | Cortex-M |
| `0x80`-`0xBF` | ESP32 and other |
| `0xC0`-`0xFF` | unallocated |

Ids extend; they never renumber. Each board's id is in
[`../boards/board-id-registry.md`](../boards/board-id-registry.md).

## 6. Roots of trust per architecture

Each choice is an ADR before any code.

- **AVR**: tfw-boot, with a software or ATECC608A tier.
- **Cortex-M**: the reference part and CI emulation target are in
  [`../cortex-m/adr-reference-part-and-emulation.md`](../cortex-m/adr-reference-part-and-emulation.md)
  ([#14](../../../../issues/14), accepted): the reference part is the
  Cortex-M7 of the NXP i.MX 95 on the FRDM-IMX95-PRO, and CI emulates the
  generic port on QEMU `mps2-an505`. The trust model is in
  [`../cortex-m/adr-trust-model-vs-tf-m.md`](../cortex-m/adr-trust-model-vs-tf-m.md)
  ([#15](../../../../issues/15), accepted): Trusted Firmware-M (TF-M) Profile
  Medium with our DICE attestation partition on the M33, MPU-only isolation on
  the M7. `make tfm-secure BOARD=stm32h573i-dk` builds the STM32H5's TF-M
  secure world ([`../cortex-m/engineering.md`](../cortex-m/engineering.md),
  remaining slice 2). The SE052F's element tier is proposed in
  [`adr-se052f-onboarding.md`](adr-se052f-onboarding.md).
  On the i.MX 95 the key tier is the EdgeLock Enclave and AHAB secure boot
  verifies the M7 image; no tfw-boot is built for the M7
  ([`../imx95/architecture.md`](../imx95/architecture.md)). On the MCXN947 the key tier is the
  EdgeLock secure subsystem (ELS)
  ([`../boards/frdm-mcxn947.md`](../boards/frdm-mcxn947.md)).
- **ESP32**: secure boot v2, flash encryption and the HMAC peripheral:
  [#16](../../../../issues/16). The P-256 DeviceID, layer 0's ES256 gate, OTA
  on `esp_ota`: [`../esp32-p4/architecture.md`](../esp32-p4/architecture.md); the port's
  slices: [`../esp32-p4/engineering.md`](../esp32-p4/engineering.md).

## 7. Support matrix

The crypto tiers are each board's `BOARD_TIERS` in its `profile.mk` (default
`soft atecc608a`, `mk/firmware.mk`).

| Architecture | Board | Crypto tiers | Status |
|---|---|---|---|
| AVR | ATmega328P | `atecc608a` only: `soft` and `auto` are refused (`BOARD_REFUSED_TIERS`) | supported |
| AVR | ATmega2560 | `soft`, `atecc608a`, `auto` (the default) | supported |
| AVR | ATmega32U4 | `soft`, `atecc608a` | supported |
| AVR | ATtiny85 | `none` only | supported |
| Cortex-M33 | Arm AN505 on QEMU `mps2-an505` (`boards/mps2-an505`) | `soft` | in progress ([#161](../../../../issues/161)): tfw-boot verifies a P-256 signature in software and boots the firmware; CI runs `make integration-test-cortex-m` |
| Cortex-M7 | Arm AN500 on QEMU `mps2-an500` (`boards/mps2-an500`) | `soft` | in progress: tfw-boot and the application run in QEMU, with MPU guard regions (the privileged/unprivileged split is not built); CI runs `make integration-test-cortex-m` and `make integration-test-cortex-m-wire` ([`../cortex-m/engineering.md`](../cortex-m/engineering.md) R3, R13) |
| Cortex-M7 | NXP i.MX 95 M7 on the FRDM-IMX95-PRO (`boards/frdm-imx95-m7`) | `soft`; `ele`, the EdgeLock Enclave provider (`src/crypto/ele/`), host-tested, built and not run | in progress (SPEC row `imx95`, [#49](../../../../issues/49)): built in CI, not run on the board ([`../boards/frdm-imx95-m7.md`](../boards/frdm-imx95-m7.md)) |
| Cortex-M33 | NXP FRDM-MCXN947 (`boards/frdm-mcxn947`) | `soft`, `enclave` (EdgeLock ELS) | in progress (SPEC row `mcxn947`): built in CI and host-tested, not run on the board ([`../boards/frdm-mcxn947.md`](../boards/frdm-mcxn947.md)) |
| Cortex-M33 | ST STM32H573I-DK (`boards/stm32h573i-dk`) | `soft`, `stm32h5` | in progress (SPEC row `stm32h5`): run on the board ([`../boards/stm32h573i-dk.md`](../boards/stm32h573i-dk.md)) |
| Cortex-M33 | ST NUCLEO-H563ZI (`boards/nucleo-h563zi`) | `soft` | in progress (SPEC row `stm32h5`): built and host-tested, not run on the board ([`../boards/nucleo-h563zi.md`](../boards/nucleo-h563zi.md)) |
| Cortex-M33 | Raspberry Pi Pico 2 W (`boards/rp2350-pico2w`) | `soft` | in progress (SPEC row `rp2350`): [`../boards/rp2350-pico2w.md`](../boards/rp2350-pico2w.md) |
| Cortex-M33 | Nordic nRF54L15-DK (`boards/nrf54l15-dk`) | `soft` | in progress (SPEC row `nrf54l15`): [`../boards/nrf54l15-dk.md`](../boards/nrf54l15-dk.md) |
| ESP32 | ESP32-P4 PoE board (`boards/esp32p4-poe`) | `hmac-p256`: secure boot v2, HMAC CDI, P-256 DeviceID from the UDS | in progress ([#48](../../../../issues/48), ADR [#16](../../../../issues/16)) |
| ESP32 | Espressif QEMU, `esp32c3` and `esp32` (`boards/esp32-qemu`) | `hmac-p256`, `none` | in progress (SPEC row `esp32`) |
| Other | | | planned ([#17](../../../../issues/17)) |
