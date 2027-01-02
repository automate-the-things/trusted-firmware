# tfw-boot — CLI

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

`tfw-boot` is a bare-metal image with no shell of its own; its CLI is the
`make` targets in `mk/boot.mk` that build, size-check, test and flash it, plus
the `tfwctl` verbs that enter a bootloader and update a device. See
[api.md](api.md) for the wire commands `tfw-boot` itself answers, and
[../development/building.md](../development/building.md) for the surrounding
build gate.

## `make bootloader` — build tfw-boot and enforce the boot-section budget

```sh
make bootloader BOARD=atmega328p BOOT_TIER=atecc608a \
     BOOT_MEASURE=atecc608a BOOT_SIG=atecc608a BOOT_OTA=0
```

| Flag | Values | Default | Required |
|---|---|---|---|
| `BOARD` | a name under `boards/` (`atmega328p`, `atmega32u4`, `atmega2560`, …) | `atmega328p` (`mk/firmware.mk`), so leaving it out builds for the 328P | no |
| `BOOT_TIER` | `soft`, `atecc608a`, `enclave` | `atecc608a` on a 4 KB section, else `soft` | no |
| `BOOT_MEASURE` | `soft`, `atecc608a` | `BOOT_TIER`; `soft` on the `enclave` tier | no |
| `BOOT_SIG` | `ed25519-donna`, `atecc608a`, `p256-soft` | the row's P-256 verifier: `atecc608a` on the element tier, `p256-soft` on the soft and `enclave` tiers; `ed25519-donna` for `bootloader-budget` and `boot-core-size` | no |
| `BOOT_OTA` | `0`, `1` | `1` with `BOOT_SIG=atecc608a` on a section other than 4 KB, else `0` | no |
| `BOOT_STORE` | `0`, `1` | `0` | no |
| `BOOT_AB` | `0`, `1`: two application slots, on `mps2-an505` and `mps2-an500` with `BOOT_STORE=1` | `0` on those boards; the `atmega2560` always has two slots | no |

`BOOT_OTA=1` and `BOOT_STORE=1` together are refused: they are two update
paths.

Produces `build/<board>/boot/<config>/tfw-boot.hex`, where `<config>`
(`BOOT_CFG`) encodes the tier, measure, signature, OTA and store choices and
the row's suffixes, so two configurations never share objects. Runs
`boot-size-check` as a prerequisite and fails the build — not just the size
report — when the linked image exceeds `BOOT_BUDGET`. When the linker says the
image does not fit, the build also runs `make boot-core-size`, below, which
prints the core's size and what it leaves a signature backend. Any other link
error prints the linker's lines and stops.

## `make bootloader-check` — build every supported configuration

```sh
make bootloader-check
```

No flags. Runs `cm-frame-bound-check`, then builds every row of
`mk/boot.mk`'s `BOOT_SUPPORTED`: the element rows of `atmega328p`,
`atmega32u4` and `atmega2560` (the 2560 also with OTA, and with the external
store, `BOOT_STORE=1`), the `atmega2560` soft row, the soft rows of the
Cortex-M boards (`mps2-an505` also with OTA, store and A/B variants,
`mps2-an500` with store and A/B only), and the `frdm-mcxn947` `enclave` row. It fails if any row stops
fitting its boot section or its load end (`__data_load_end`) runs past
`BOOT_LOAD_LIMIT`. Part of `make ci`.

## `make bootloader-candidate` — measure a row before it is supported

```sh
make bootloader-candidate BOOT_CANDIDATE=atmega32u4:atecc608a:atecc608a:atecc608a:0:1
```

`BOOT_CANDIDATE` is required: the six fields of a `BOOT_SUPPORTED` row,
`BOARD:BOOT_TIER:BOOT_MEASURE:BOOT_SIG:BOOT_OTA:BOOT_STORE`. It builds the row
and checks its size and load end as `bootloader-check` does, and exits non-zero
when it does not fit. It refuses a row that is already supported. A candidate
that fits is still refused by `bootloader` and `boot-flash` until it is in
`BOOT_SUPPORTED`.

## `make bootloader-budget` — the per-component size breakdown

```sh
make bootloader-budget BOARD=atmega328p BOOT_SIG=atecc608a
```

Same flags as `bootloader`. Compiles every core source file and the selected
signature backend individually, without LTO, and prints each one's size,
followed by the linked core size (via `boot-core-size`, with LTO) and the
signature backend's peak stack frame. This is how the numbers in
[architecture.md](architecture.md) and `boot/boot_verify.h` are produced —
reproduced, not asserted.

## `make boot-core-size` — the core alone, without a signature backend

```sh
make boot-core-size BOARD=atmega328p
```

| Flag | Values | Required |
|---|---|---|
| `BOARD` | a board name; `atmega328p` when left out | no |
| `BOOT_TIER`, `BOOT_MEASURE`, `BOOT_SIG`, `BOOT_OTA`, `BOOT_STORE` | as for `bootloader` | no (defaults as for `bootloader`) |

Links the core (measure, OTA/recovery, EEPROM, CDI, boot decision) with
`tfw_boot_verify`, `tfw_boot_pubkey` and `tfw_boot_cose_alg` resolved to zero by
`--defsym`. **Not a bootloader and not flashable** — it exists only to answer
how much budget a signature backend has to fit in.

## `make bootloader-reproducible` — two builds, byte-identical

```sh
make bootloader-reproducible BOARD=atmega328p BOOT_TIER=atecc608a
```

| Flag | Values | Required |
|---|---|---|
| `BOARD` | a board name; `atmega328p` when left out | no |
| `BOOT_TIER`, `BOOT_MEASURE`, `BOOT_SIG`, `BOOT_OTA`, `BOOT_STORE` | as for `bootloader` | no (defaults as for `bootloader`) |

Builds twice, each in a `git archive HEAD` copy of the tree (no `build/`, no
untracked or uncommitted file; `SOURCE_DATE_EPOCH` is the commit time), and
compares the `.hex`. Exits non-zero and prints
`NOT REPRODUCIBLE: <image> differs between <dir-a> and <dir-b> from byte <n>`
on any difference.

## The expected firmware hash, from source

```sh
SOURCE_DATE_EPOCH=1700000000 make firmware BOARD=atmega2560 CRYPTO=soft
python3 scripts/fwhash.py [--image-len N] [--base ADDR] [--size N] [--write-image FILE] <hex>
```

| Flag | Values | Default | Required |
|---|---|---|---|
| `--image-len` | the trailer's `image_len`, decimal or `0x` hex | one past the last byte the HEX names, less `--base` | no |
| `--base` | the application region's first address, `TFW_APP_REGION_BASE` | `0`, where AVR's application starts | no |
| `--size` | the application region's length in bytes | 16 MiB | no |
| `--write-image` | a file to write the measured bytes, `[base, base + image_len)`, to | none | no |
| `--part` | `NAME:BASE:SIZE:FILE`, repeatable: split a set of images and write the part in `[BASE, BASE + SIZE)` to `FILE`, instead of measuring | none | no |
| `--keep-out` | `BASE:SIZE`, repeatable, with `--part`: a range no part may reach | none | no |
| `--sector` | with `--part`: the erase unit each part's region must be whole sectors of | none | no |

`<hex>` is the application's `trusted-firmware.hex` in its build directory
(`TARGET` in `mk/firmware.mk`). It prints `<measurement>  <image_len>  <file>`: SHA-256 over `[base, base + image_len)`,
the value `tfw_boot_measure` (`boot/measure/measure_soft.c`) computes on every
reset from `TFW_BOOT_APP_BASE`, the trailer carries and the device attests. A byte the HEX does not name
is erased flash, `0xFF`, as the part reads it (`objcopy -O binary` would fill
it with `0x00`). `make provenance` takes its `fwhash_sha256` and `image_len`
with this tool, with `--base $(FWHASH_BASE) --size $(FW_SLOT_SIZE)`.
`FWHASH_BASE` and `FWHASH_SIZE` come from the board's profile (default `0`
and `FLASH_TOTAL`; `mps2-an505`'s slot starts at `0x38000000`, `0x38040000`
on its A/B row, and is 128 KiB). `FW_SLOT_SIZE` is `FWHASH_SIZE` less the
128-byte trailer on a board with a tfw-boot row, and all of `FWHASH_SIZE` in a
`TFM_NS=1` build, which TF-M's BL2 boots. So on a board tfw-boot boots, the
manifest names the hash the device attests. In a `TFM_NS=1` build it names the
image's hash, not an attested one: the DICE partition's development inputs
report a fixed firmware hash (`src/tz/tfm/dice_inputs_dev.c`), and without them
the partition answers `TFW_ERR_NOT_PROVISIONED`
(`src/tz/tfm/dice_inputs_none.c`). `make provenance` writes
the release `.bin` (which `make suit-tbs` reads) with `--write-image`.
`fwhash.py` exits 1 on a malformed HEX: a
bad checksum, a truncated file, two records naming one byte, an unknown record
type, a record outside `[base, base + size)`, or an empty image. One fixed image and its measurement are pinned as
literals in `scripts/test_fwhash.py` and, measured by `tfw_boot_measure` itself,
in `test/unit/boot/test_boot_measure.c`.

`scripts/test_reproducible.py`, run by `make scripts-test`, builds the
application and tfw-boot of the `atmega2560` soft base row twice, from two
copies of the tree without `build/`, `coverage/` or `.git` in two different directories,
with `SOURCE_DATE_EPOCH` set and `TZ` different, and fails unless both HEX files
and their measurements are identical. It needs avr-gcc and fails without it
(run it in the toolchain image, `scripts/in-toolchain-image.sh`); it never
skips.

## `make boot-flash` — write tfw-boot to the board

```sh
make boot-flash BOARD=atmega328p BOOT_TIER=atecc608a BOOT_MEASURE=atecc608a \
     BOOT_SIG=atecc608a BOOT_OTA=0 ISP_PROG=usbasp ISP_PORT=usb
```

| Flag | Values | Default | Required |
|---|---|---|---|
| `BOARD` | a board name | `atmega328p` | no |
| `BOOT_TIER`, `BOOT_MEASURE`, `BOOT_SIG`, `BOOT_OTA`, `BOOT_STORE` | a supported row for `BOARD`, below | the board's supported row: `atecc608a`, `atecc608a`, `atecc608a`, `0`, `0` on a 4 KB section; `soft`, `soft`, `p256-soft`, `0`, `0` on the 2560 | no |
| `ISP_PROG` | any `avrdude -c` programmer id | `usbasp` | no |
| `ISP_PORT` | any `avrdude -P` port | `usb` | no |
| `BOOT_FIRST_FLASH` | `0`, `1` | `0` | no: the board's first boot flash, below |
| `BOOT_EEPROM_RESTORE` | `0`, `1` | `0` | no: only when `EESAVE` is not programmed, below |

On AVR it writes over ISP; on Cortex-M it writes through the debug probe,
after `board-record`. The `ISP_*`, `BOOT_FIRST_FLASH` and
`BOOT_EEPROM_RESTORE` flags are AVR only.

On AVR it is **not** the `arduino` bootloader programmer — that one talks *to* a
bootloader, and the boot section is the one region a running bootloader
cannot write to itself. This target requires an ISP programmer.

`bootloader` and `boot-flash` build the configuration their variables name, so
they must name one that fits. Each refuses any other before building anything,
and names the rows that fit `BOARD`. The rows are `BOOT_SUPPORTED` in
`mk/boot.mk`, the set `make bootloader-check` builds. Every element row needs an
ATECC608 on the board's I²C bus: the ATECC608C on the MIKROE-6774 on the bench,
build name `atecc608a`. The soft row needs no element; it verifies the same
P-256 signature in software (`BOOT_SIG=p256-soft`).

Measured with avr-gcc 14.2.0, tfw-boot built with `-mcall-prologues`: the
supported rows with `make bootloader`, the others with
`make bootloader-candidate`, since `make bootloader` refuses them. "Over" is
how far past the boot section the link runs:

| Board | Boot section | `BOOT_TIER` `BOOT_MEASURE` `BOOT_SIG` | `BOOT_OTA` | Flash | SRAM | `boot-flash` |
|---|---|---|---|---|---|---|
| `atmega328p` | 4 096 B | `atecc608a` `atecc608a` `atecc608a` | `0` | 3 698 | 383 / 2 048 | yes |
| `atmega32u4` | 4 096 B | `atecc608a` `atecc608a` `atecc608a` | `0` | 3 700 | 383 / 2 560 | yes |
| `atmega2560` | 8 192 B | `atecc608a` `atecc608a` `atecc608a` | `1` | 8 138 | 1 065 / 8 192 | yes: the AVR row with the serial OTA session (swap-move, trial) |
| `atmega2560` | 8 192 B | `atecc608a` `atecc608a` `atecc608a` | `0` | 3 756 | 383 / 8 192 | yes |
| `atmega2560` | 8 192 B | `atecc608a` `atecc608a` `atecc608a` | `0`, `BOOT_STORE=1` | 7 056 | 901 / 8 192 | yes: the external store's copy, swap-move, trial |
| `atmega2560` | 8 192 B | `atecc608a` `soft` `atecc608a` | `0` | 5 714 | 383 / 8 192 | no: it fits, but it is not a supported row |
| `atmega2560` | 8 192 B | `soft` `soft` `p256-soft` | `0` | 8 164 | 306 / 8 192 | yes: 28 bytes spare |
| `atmega2560` | 8 192 B | `soft` `soft` `p256-soft` | `0`, `BOOT_STORE=1` | 3 254 over | — | no: not a row; it sheds OTA, never verification |
| `atmega2560` | 8 192 B | `soft` `soft` `p256-soft` | `1` | 3 984 over | — | no: not a row; it sheds OTA, never verification |
| `atmega328p` | 4 096 B | `soft` `soft` `p256-soft` | `0` | 3 992 over | — | no: not a row; the 328P is element-only |
| `atmega32u4` | 4 096 B | `soft` `soft` `p256-soft` | `0` | 3 996 over | — | no: not a row |
| `attiny85` | none | — | — | — | — | no: the part has no boot section |

`bootloader` refuses every other combination. The defaults name the board's
supported row: the verifier is P-256 on every row, so `BOOT_SIG` defaults to
`atecc608a` on the element tier and `p256-soft` on the soft and `enclave` tiers.
The soft rows are built at micro-ecc's `UECC_OPT` default, `0` (`mk/boot.mk`). The 2560 soft base
row is the one configuration without the element that fits.

That row boots slowly: it verifies the P-256 signature in portable C on an
8-bit core, about 303 s from reset to the application's first byte at 16 MHz.
The time was measured under simavr, not on a board, and
`test_the_soft_base_row` (`test/integration/simavr/boot_harness.c`) prints it on
every run. An element row leaves the hash and the verify to the ATECC608A and
does not pay it.

### The chip erase, and the EEPROM

Over ISP a flash page cannot be rewritten without a chip erase, so writing the
boot section erases the part: the application goes, the lock bits are cleared,
and the EEPROM goes too unless `EESAVE` is programmed
([../security/fuses-and-lockbits.md](../security/fuses-and-lockbits.md)). The
EEPROM holds the platform block, so a bare erase loses the device's serial and
with it its identity. `boot-flash` therefore never erases blind. It reads the
fuse that holds `EESAVE` first:

| Board | `EESAVE` | Where it is stated |
|---|---|---|
| `atmega328p`, `atmega32u4`, `atmega2560` | high fuse (`hfuse`) bit 3; programmed when it reads 0 | `BOOT_EESAVE_FUSE`, `BOOT_EESAVE_BIT` in `boards/<board>/profile.mk` |

- **`EESAVE` programmed:** it flashes, and the erase keeps the EEPROM.
- **`EESAVE` not programmed:** it refuses and exits non-zero, printing the
  three ways on:
  - program `EESAVE` first, with the exact command for this board worked out
    from the fuse byte it just read (bit 3 cleared, nothing else changed), e.g.
    for a Mega reading `0xd8`:
    `avrdude -pm2560 -cusbasp -Pusb -U hfuse:w:0xd0:m`;
  - or, on the board's first boot flash, run it again with
    `BOOT_FIRST_FLASH=1` (SPEC `device-provisioning`). Before it writes anything it reads every fuse byte, the lock
    byte, the EEPROM and the flash, and writes the factory record,
    `build/records/factory-<board>-<UTC timestamp>.mk` (the `FACTORY_*` lines
    of the board's `profile.mk`) beside the two raw reads. Then it writes that same
    fuse byte with the `EESAVE` bit cleared and nothing else changed, reads it
    back, and refuses before the erase unless it reads the value written. On
    a part whose `EESAVE` is already programmed it flashes as usual and
    writes no record. It does not combine with `BOOT_EEPROM_RESTORE=1`;
  - or run it again with `BOOT_EEPROM_RESTORE=1`. It reads the EEPROM to
    `build/records/eeprom-<board>-<UTC timestamp>.hex`, erases and flashes,
    writes the EEPROM back with `-D`, reads it back and compares. A failure or
    a mismatch exits non-zero and leaves the saved file in place, with the
    command that writes it back. On success the saved copy is kept.

`make clean` keeps `build/records/` and everything in it.

`boot-flash` writes no fuse except that one bit under `BOOT_FIRST_FLASH=1`.
`scripts/test_boot_flash_eesave.py` (`make scripts-test`) runs each case
against a stand-in `avrdude`, on every board whose profile names `EESAVE`.
An AVR board with no `BOOT_EESAVE_*` in its
profile is refused at parse time. How the application then gets onto the board
is in [user.md](user.md).

## `make boot-provision-uds` and `make lock-check` — the soft root's UDS

On the `atmega2560` soft row the UDS and the image public key sit in the boot
section, and `boot-flash` writes the image without them. `boot-provision-uds`
takes its place: it needs `BOOT_PUBKEY`, a PEM `PUBLIC KEY`, and
`BENCH_PUBKEY`, the bench key's public half in PEM, which `BOOT_PUBKEY` must
not be. It puts the `BOOT_PUBKEY` key and a fresh UDS in a temporary copy of
`tfw-boot`, and flashes it with `boot-flash`'s checks. It refuses a board with
no soft row, a board whose profile names no `LB1` and `LB2` in
`BOOT_LOCK_PROGRAMMED`, a part whose `LB1` or `LB2` is programmed, and a
network programmer (`net:`) in `ISP_PORT`.

Neither target writes a lock bit: the operator programs them by hand. The one
target that writes the lock byte is `make board-restore`, which puts back the
factory value the board's profile records (`FACTORY_LOCK`).
`lock-check` reads the lock byte over ISP and
refuses the part unless every bit `BOOT_LOCK_PROGRAMMED` names is programmed;
until then a programmer can read the UDS. The procedure is in
[../device-provisioning/user.md](../device-provisioning/user.md).

## `make boot-test` — the host unit suite

```sh
make boot-test
```

No flags. Builds and runs the `test/unit/boot/test_*.c` binaries, most of them
against `test/mock/boot_hal_mock.c`, and reports pass/fail per binary. The
ESP32 layer 0 tests are among them. It also runs the Cortex-M driver tests kept
beside their HAL (`boot/hal/cortex-m/`, `src/hal/cortex-m/`) and
`test_sha256_small`, the SHA-256 tests on tfw-boot's small SHA-256.

## `make integration-test-boot` — the simavr cross-implementation suite

```sh
make integration-test-boot
```

No flags. Runs `integration-test-boot-1`, `-2`, `-3` and `-4` in order, all on
`atmega2560` under simavr:

- part 1: `uecc-avr-vectors-run`; `boot-harness-run` on the element row with
  `BOOT_OTA=1`; the store row (`BOOT_STORE=1`) in the `store`, `net` and
  `net-attest` (each on the W5100 and the W5500), `net-gate` and `net-dhcp`
  modes;
  `boot-bridge-run`; `integration-test-boot-upgrade`;
- part 2: the soft row in `soft` mode;
- part 3: the soft row in `net-identity` mode;
- part 4: the soft row with an `ALIAS_UCCS_V3=1` image, in `net-bridge` mode. The
  Go SDK reads `ATTEST_CERT` over the bridge and checks the `fw` and `app`
  layers, once with the example application and once with one that reports no
  evidence.

Part of `make ci`; requires the simavr toolchain the CI image provides.

## `tfwctl reset boot` — enter the bootloader from a running application

```sh
tfwctl [--baud 115200] [--timeout 10s] <port> reset boot
```

| Flag | Type | Default | Required |
|---|---|---|---|
| `--baud` | int | `serialport.DefaultBaud` | no |
| `--json` | bool | `false` | no |
| `--timeout` | duration | `10s` | no |
| `--boot-wait` | duration | `tfw.DefaultBootWait` (2 s) | no |

Sends `TFW_CMD_RESET` with the bootloader-mode argument; the application
acknowledges, then resets. It refuses with:

- `TFW_ERR_AUTH_REQUIRED`, on an image that links the operator auth session,
  until `auth` has opened one. On a board that resets on open, run both in one
  connection: give `reset boot` after the `--` of
  [`auth`](../host-sdk/cli.md#commands);
- `TFW_ERR_UNSUPPORTED`, from an image with no boot section, an ESP32 image,
  and an A/B image that stages into the external store (`OTA_STAGE=1`), which
  is updated with the OTA verbs below.

On AVR, with `BOOTRST` programmed, every reset runs `tfw-boot` first. The verb
adds a one-shot request: on a `BOOT_OTA=1` row `tfw-boot` then opens an update
session before it starts the application. The session is time-limited, and when
it ends `tfw-boot` measures and verifies the application as at any reset. The
request is cleared when it is read, so the next reset is an ordinary one.

## The OTA verbs

The OTA commands (see [api.md](api.md) and [../ota/api.md](../ota/api.md))
have Go SDK bindings (`sdk/go/ota.go`, `sdk/go/upload.go`) and `tfwctl`
subcommands:

- `ota-stage [--activate[=now] --sig=<128 hex digits>|--sig-file=<path>] <image>` sends `OTA_BEGIN`/`OTA_DATA`…/`OTA_END`
  (`Upload`)
  (then, with `--activate`, `OTA_ACTIVATE` on the same connection);
- `ota-status` sends `OTA_STATUS`;
- `ota-info <slot>` sends `OTA_INFO` for the running (0) or staged (1) slot;
- `ota-activate [now]` and `ota-confirm` send `OTA_ACTIVATE` and `OTA_CONFIRM`,
  each preceded by `OTA_AUTH` (0x6F) with the row key's signature
  (`--sig=<128 hex digits>` or `--sig-file=<path>`).

The same SDK calls (`StageImage`, `Upload`, `OTAStatus`) drive `tfw-boot`'s
own session on a `BOOT_OTA=1` row, after `reset boot`.
