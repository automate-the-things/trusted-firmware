# Boards — engineering

> **Status: NORMATIVE** · Scope: the `boards` row · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

How the `boards` row of [SPEC.md](../SPEC.md) is held true on `main`. The rules
for writing a board are in [adding-a-board.md](adding-a-board.md); the ids are in
[board-id-registry.md](board-id-registry.md).

## Files

| File | Purpose |
|---|---|
| `boards/<board>/board_profile.h` | the board's constants: name, id, hwmodel board number, pin, port, PWM and ADC counts, flash and EEPROM sizes, the boot region |
| `boards/<board>/board.c` | the three tables: `tfw_board_ports`, `tfw_board_pins`, `tfw_board_pwms` |
| `boards/<board>/profile.mk` | `ARCH`, the part (`MCU`, or `QEMU_MACHINE` for an emulated board), the budgets and totals, the boot geometry, `BOARD_TIERS` |
| `test/unit/test_board_<short>.c` | the board's descriptor test; `<short>` is the directory name less an `atmega` prefix |
| `scripts/board-check.py` | the host check below, run by `make scripts-test` |
| `scripts/test_board_check.py` | its tests, and the run on this tree |
| `test/integration/cortex-m/cm_image.c` | signs a silicon Cortex-M board's bench set, and verifies it (`cm_image verify`) |
| `scripts/test_cortex_m_dk_set.py` | the set made from small blobs, and refused with a byte changed |

## Invariants

`scripts/board-check.py` reads every `boards/*/` directory as data, with no
compiler, and fails when any of these is false:

- The directory has the three board files and a descriptor test.
- `ARCH` is stated and `mk/arch/<ARCH>.mk` exists.
- `TFW_BOARD_NAME` is the directory name.
- `TFW_BOARD_ID` lies in the registry's range for the board's family (avr
  0x01–0x3F, cortex-m 0x40–0x7F, esp32 0x80–0xBF), and no two boards share one.
- `TFW_HWMODEL_BOARD` is defined and lies in 1–65535, and no two boards share one.
- The registry's Allocated ids table and `sdk/go/boardid.go` (constants and
  `boardNames`) each give every board its own id, allocate no id twice, and name
  no directory that does not exist. The registry's Ranges table and
  `boardid.go`'s `Family()` ranges agree range for range, checked the same way.
- A board with a budget names its part, and the part is one the check knows.
  `PARTS` in the script holds each part's flash, SRAM, SRAM start, EEPROM and
  boot section, and where they apply its flash start and the end of its boot
  region, each row citing its source. The `stm32h563zit6` and `mimx9596-m7` rows
  are marked TO CONFIRM.
- Every budget is at most its total. `FLASH_TOTAL`, `RAM_TOTAL`,
  `TFW_FLASH_TOTAL` and `TFW_EEPROM_SIZE` are the part's.
- On a part with a boot section, `RAM_END` is the last SRAM address,
  `BOOT_BASE + BOOT_SECTION` is the end of the part's boot region where
  `PARTS` gives one, else the top of flash, and `BOOT_BASE` is
  `TFW_BOOT_REGION_BASE`.
- A board with a boot section, its own (`BOOT_SECTION`) or its part's, states
  its `BOARD_TIERS`.
- No board lists `optiga` in `BOARD_TIERS`. It is a measurement, a row of
  `BOARD_ROWS`, until row `optiga-trust-m` names a board.
- On a part with no boot section, `BOARD_TIERS` is exactly `none`, and
  `profile.mk` states no boot geometry. No `BOOT_SUPPORTED` row in
  `mk/boot.mk` names a board without `BOOT_SECTION`.
- No profile names a `boot` evidence layer (a `*_LAYER_BOOT` define, or `boot`
  in a `*_LAYERS` list) while `include/tfw/boot.h` has no
  `TFW_BOOT_HO_BOOT_MEASUREMENT`: without that hand-over field the image has no
  measurement of tfw-boot to report.
- Each table has the row count its `TFW_*_COUNT` declares.
- In every pin row:
  - the port is below `TFW_PORT_COUNT`;
  - the bit is within the architecture's port width (8 on avr, 32 on cortex-m
    and esp32);
  - the ADC channel is below `TFW_ADC_COUNT`;
  - the PWM unit is below `TFW_PWM_COUNT`.
- No two pins share a port bit, an ADC channel or a PWM unit.
- `TFW_PIN_ADC` comes with an ADC channel and `TFW_PIN_PWM` with a PWM unit,
  never with `TFW_PWM_RSVD`.
- A pin with no port is not `TFW_PIN_DIGITAL`, and every pin is digital or ADC.
- Every `TFW_*_PIN` and `TFW_*_PIN_<NAME>` define in the profile is below
  `TFW_PIN_COUNT`.
- The code of `src/core`, `src/caps` and `src/proto` names no directory under
  `boards/`, in a string or as part of an identifier. Comments are not read.
  Names of parts and board ids are not checked: a part's port lives under
  `src/hal/`, and a gate may hold itself to one board id
  (`src/core/ota_gate_imx95.c`).

A failure names the board and the value. A value that fails is wrong in the
board or missing from the registry; it is never fixed by editing the check.

### The signed set of a silicon Cortex-M board

`make cortex-m-dk-image` builds and signs tfw-boot, the application and a
platform block for each board of `CM_DK_BOARDS`
(`mk/arch/cortex-m-targets.mk`): the STM32H573I-DK, the NUCLEO-H563ZI, the
FRDM-MCXN947 and the Pico 2 W. It ends in `make cm-dk-verify`, which splits both packed HEX files as
`make bench-flash` does and fails when any of these is false:

- tfw-boot is the build's, byte for byte, outside its key slot and its UDS
  slot. The unprovisioned set's UDS slot is erased.
- The slot holds the build's application, erased bytes, then a trailer for this
  board that measures the application and verifies under tfw-boot's key.
- The platform block parses and pins the hash of that key.
- `addrs.env` gives the parts' addresses and the DeviceID of tfw-boot's UDS.

A set is not a board write. `make bench-flash` takes the boards of
`CM_BENCH_BOARDS`, the same four, and refuses any other board and a board
with no factory record (`scripts/test_cortex_m_flash.py` holds that).

## Row status

The `boards` row of [SPEC.md](../SPEC.md), requirement by requirement, on
`main`. **Shipped** means the requirement is in the tree and a test pins it.
**Unpinned** means it holds but no test would catch a break.

| Requirement | Status | Implemented at | Pinned by |
|---|---|---|---|
| A board is data: a profile, pin tables and build budgets | shipped | `boards/<board>/{board_profile.h,board.c,profile.mk}`; rules in `adding-a-board.md` | `make scripts-test` (`test_board_check.py`, `TestRepository`); `make board-sweep`, each board's descriptor test against its own profile |
| Adding a board touches nothing under `src/` unless the part lacks a peripheral | shipped | `src/core/board_lookup.c` reads the tables; the shared sources name no board, checked by `scripts/board-check.py` | `test_board_check.py` `TestSharedSources` and `TestRepository` |
| ATmega328P, ATmega2560, ATmega32U4 and ATtiny85 are registered | shipped | `board-id-registry.md` ids 0x01–0x04; `sdk/go/boardid.go` | `test_board_check.py` `TestRepository`; `sdk/go/boardid_test.go` `TestBoardIDsAreThePublishedValues` |
| Each board names the crypto tiers it can carry | shipped | `BOARD_TIERS` in `profile.mk`; atmega328p states `atecc608a` (`CRYPTO ?= atecc608a`) and refuses `soft` and `auto` (`BOARD_REFUSED_TIERS`); no board with a boot section leaves it to `mk/firmware.mk`'s default | `test_board_check.py` `TestTiers`, `TestOptiga` and `TestRepository`; `make firmware-matrix`, every board at every tier (CI only: it needs avr-gcc) |
| A part with no boot section reports the none tier | shipped | `boards/attiny85/profile.mk` (`BOARD_TIERS := none`, `CRYPTO ?= none`); `src/crypto/none/provider.c` answers `TFW_CRYPTO_NONE` | `test_crypto_none.c` `test_reports_the_unattested_tier`; `test_board_check.py` `test_no_boot_part_with_a_soft_tier_fails`, `test_no_boot_part_takes_no_default_tiers` |
| Board ids come from the board-id registry | shipped | `TFW_BOARD_ID` in each `board_profile.h`, checked by `scripts/board-check.py` | `test_board_check.py` `TestIds` and `TestRepository`; `test_duplicate_id_fails` |

## Tests

- `make scripts-test` runs `scripts/test_board_check.py`. Its fixture tree has
  two boards, one with a boot section and one without. Each test breaks one fact
  and asserts the failure that names it. `TestRepository` runs the check on this
  tree, so a board that breaks an invariant fails the gate.
- `make scripts-test` also runs `scripts/test_cortex_m_dk_set.py`. It makes each
  board's set from small blobs in the place of the two builds, with no cross
  compiler, then changes one byte in each part of the Pico 2 W's and asserts the
  refusal that names it. The set of the real images needs the Arm compiler.
- `make board-sweep` compiles every board's descriptor test against that
  board's profile and runs it, with the host compiler.
- `make firmware-matrix` builds every board at every tier its profile claims,
  and fails on a budget. A board whose profile sets `IMAGE_TARGET` (the ESP-IDF
  boards) is not in it. It needs the target compilers, so only CI runs it.

## Open

- A board added on a branch must add its registry row, its `sdk/go/boardid.go`
  constant and name, and its part's `PARTS` row in `scripts/board-check.py` in
  the same change, or `make scripts-test` fails.
