# Application SDK — engineering

> **Status: NORMATIVE** · Scope: trusted-firmware, SPEC row `application-sdk` · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

## Exported surface

Public, in `include/tfw/app.h`. The application defines the first seven; the
firmware defines the rest.

| Symbol | Defined by | Purpose |
|---|---|---|
| `tfw_app_descriptor` | application | `const tfw_app_descriptor_t`, in flash (`TFW_PROGMEM`) |
| `tfw_app_init` | application | `tfw_status_t (void)`, once at boot |
| `tfw_app_run` | application | `void (tfw_ms_t now_ms)`, every superloop pass |
| `tfw_app_shutdown` | application | `void (void)`, before a commanded reset |
| `tfw_app_before_update` | application | `void (void)`, before a reset into the bootloader |
| `tfw_app_after_update` | application | `tfw_status_t (void)`, once on the trial boot of a new image |
| `tfw_app_evidence` | application | `tfw_status_t (uint8_t out[TFW_APP_EVIDENCE_LEN])`, 32 bytes for the measurements claim (273) |
| `tfw_app_command` | application, optional (`APP_COMMANDS := yes`) | `tfw_status_t (uint8_t op, tfw_reader_t *r, tfw_writer_t *w)`, one `APP_CMD` sub-op, only while running |
| `tfw_app_session_ok` | firmware | `uint8_t (void)`, answers whether an authenticated session is open, for a sub-op that gates itself; 1 in an image that links no session |
| `tfw_app_config_read` | firmware | read the application's EEPROM region |
| `tfw_app_config_write` | firmware | write the application's EEPROM region |
| `TFW_APP_STATIC_CHECK(caps, ota)` | firmware | compile-time compatibility check, used at file scope |
| `TFW_APP_MAGIC`, `TFW_APP_ABI`, `TFW_APP_NAME_LEN`, `TFW_APP_PROFILE_LEN`, `TFW_APP_EVIDENCE_LEN`, `TFW_APP_OTA_*`, `TFW_APP_CAP(bit)`, `TFW_APP_CONFIG_BASE` | firmware | descriptor constants |

Capability bit numbers are named in `include/tfw/config.h` as
`TFW_CAPBIT_GPIO` (0) to `TFW_CAPBIT_ATTEST_CSR` (15). They are the bit numbers
`TFW_FEATURE_BITMAP` and the CAPS `Features` field already use. Naming them
changed no value.

Internal, in `src/core/app_runner.h`. Applications must not include it.

| Symbol | Caller |
|---|---|
| `tfw_app_runner_start(void)` | `startup()` in `src/main.c`, `boot()` in `tools/tfwsim/main.c` |
| `tfw_app_runner_poll(void)` | the superloop, and tfwsim's `pump()` |
| `tfw_app_runner_stop(uint8_t for_update)` | `tfw_sys_poll()` in `src/caps/sys.c`, before the reset |
| `tfw_app_runner_state(void)` | `tfw_ota_trial_after_init()` in `src/core/ota_trial.c`, and tests |
| `tfw_app_runner_after_update(void)` | `tfw_ota_trial_after_init()` in `src/core/ota_trial.c` |
| `tfw_app_runner_evidence(out)` | the alias certificate mint: `src/caps/attest.c`, `src/caps/alias_tmpl_v3.c` |
| `tfw_app_runner_overruns(void)` | tests |
| `tfw_app_runner_reset_state(void)` | tests |
| `tfw_app_cmd_info(r, w)` | the dispatcher, for APP_INFO, through `src/core/commands.def` when `TFW_FEATURE_APP` is on |
| `tfw_app_cmd_command(r, w)` | the dispatcher, for APP_CMD (0x07), through `src/core/commands.def` in the same `TFW_FEATURE_APP` block; it calls `tfw_app_command` only in `RUNNING` |

Link-time selection, in `mk/app.mk`, `mk/firmware.mk` and `mk/host.mk`:

| Build | Runner | Application objects |
|---|---|---|
| `make firmware BOARD=<b>` | `src/core/app_runner_none.c` | none |
| `make firmware APP_DIR=<path> BOARD=<b>` | `src/core/app_runner.c` | `$(APP_SRCS)` from `<path>/app.mk` |
| `make tfwsim` | `src/core/app_runner_none.c` | none |
| `make tfwsim APP_DIR=<path>` | `src/core/app_runner.c` | the application's, against the mock HAL |
| unit tests (`HOST_LIB_SRCS`) | `src/core/app_runner.c` | `test/mock/app_mock.c`, a call-recording application |

A build that links `app_runner.c` also defines `TFW_FEATURE_APP=1`, which
puts APP_INFO and APP_CMD in the command table: `APP_DEFS` in `mk/app.mk`, and
`HOST_APP_DEFS` for the unit tests. The no-application rows define nothing.

The no-application rows link no runner, no descriptor and no configuration
code. `app_runner_none.c` defines the runner's entry points empty, so under
`-flto` the calls in `startup()`, the superloop and `tfw_sys_poll()` inline to
nothing. An
application build costs the runner and the application. Applications target
boards with room: one that does not fit the ATmega32U4 ATECC608A tier is
expected, and no budget is raised for it.

Measured with avr-gcc 14.2.0 (Debian 13, binutils-avr 2.43.50, avr-libc 2.2.1),
`make firmware BOARD=<b> CRYPTO=<t>`, sizes from `avr-size`: flash is `.text` +
`.data`, RAM is `.data` + `.bss`, in bytes. The example application is
`APP_DIR=test/app/example`. The ATmega2560 images carry Ethernet, the board's
default.

| Board | Tier | No application | Example application |
|---|---|---|---|
| atmega328p | atecc608a | 17344 flash / 881 RAM | 18302 flash / 894 RAM |
| atmega2560 | soft | 28418 flash / 1053 RAM | 29290 flash / 1066 RAM |
| atmega2560 | atecc608a | 29184 flash / 1179 RAM | 30068 flash / 1192 RAM |
| atmega32u4 | atecc608a | 14250 flash / 809 RAM | not measured |

The budgets are 28672 flash and 1024 RAM on the ATmega328P, 65536 and 2048 on
the ATmega2560, 14336 and 1280 on the ATmega32U4 (`FLASH_BUDGET` and
`RAM_BUDGET` in each `profile.mk`). The 328P is element-only:
`CRYPTO=soft` is refused on it (`boards/atmega328p/profile.mk`). With `ETH=1`
the 328P's example image fails `size-check`.

The `build` stage runs
`app-firmware-check` with `BOARD=atmega2560` and `BOARD=mps2-an505`
(`mk/stages.mk`).

The runner and the example application cost 872 to 958 bytes of flash and 13 of
RAM.

## The descriptor

```
off  size  field            meaning
 0    4    magic            TFW_APP_MAGIC, the bytes "TFWA"
 4    1    abi              TFW_APP_ABI the application was built against; 1 today
 5    1    ota_slots        image slots the update story needs: 0 none, 1 single, 2 A/B
 6    1    version_major
 7    1    version_minor
 8    2    version_patch
10    2    config_len       bytes of EEPROM the application owns, from TFW_APP_CONFIG_BASE
12    4    required_caps    CAPS Features bits the application needs
16   16    name             ASCII, NUL-terminated and NUL-padded, 1..15 characters
32   32    profile          ASCII, NUL-terminated and NUL-padded, 0..31 characters:
                            the device profile the device onboards under
```

64 bytes, every field naturally aligned, with `_Static_assert` on the size and
on each offset. It is a `const` object in flash, so it is inside the region
tfw-boot measures and `FWHash` covers it. Its address is not fixed. Tools find
it by the symbol name in the ELF, or scan the image for the magic. A host
reads every field but the magic over the wire with APP_INFO
([api.md](api.md#app_info)).

`profile` names the device profile that go-trusted-platform onboards a device
running this application under. The namespace is go-trusted-platform's. The
firmware carries the string and never interprets it; empty means the
platform's default profile.

`abi` is the version of this interface: the hook set, their signatures and the
descriptor layout. Any change that would make an application built against the
old header misbehave raises it. Additions that an old application cannot
observe do not.

## Invariants

1. **The runner is the only caller of a hook.** Nothing else in `src/` names a
   `tfw_app_*` hook.
2. **Hooks are called in one order.** `init` exactly once. Then `run` zero or
   more times. Then at most one stop: `before_update` (update resets only:
   `RESET` mode 1, `OTA_ACTIVATE` mode 1, and `RESET` mode 0 after an
   `OTA_ACTIVATE` mode 0) followed by `shutdown`. Nothing is called after `shutdown` until the next
   reset.
3. **No hook is called unless `init` returned `TFW_OK`.**
4. **The descriptor is checked before `init`.** An application that fails the
   check is never called at all.
5. **The firmware without an application is the firmware before this
   interface.** It links `app_runner_none.c`, whose empty entry points inline
   away, so it costs no flash. The call sites are the same, so the default
   build exercises them. The wire is unchanged: it has no APP_INFO entry and
   answers `TFW_ERR_UNKNOWN_CMD` as it always did, and `make verify-vectors`
   passes with no existing vector moved.
6. **An application compiles against public headers only.** Its include path
   is `include/`, the board directory (for `board_profile.h`, which
   `config.h` pulls in) and a directory that holds the architecture's
   `hal_types.h` and nothing else (for the opaque `tfw_pinref_t`). There is no
   `-Isrc` and no HAL directory. An application that includes a
   firmware-internal header fails to compile.

## Lifecycle and timing

The run budget is a knob in `include/tfw/config.h`. The other budgets are
contract numbers: they are not measured, because the runner cannot see time
pass (`init`) or cannot report afterwards (the stop hooks).

| Hook | Called | Budget |
|---|---|---|
| `init` | once, at the end of `startup()`, after transport init, **before interrupts are enabled** | 20 ms, not measured: the tick does not run yet |
| `run` | once per superloop pass while RUNNING, after transport, scheduler and sys have polled | `TFW_APP_RUN_BUDGET_MS`, default **2 ms**, measured |
| `before_update` | from `tfw_sys_poll()`, after the reply has drained of a `RESET` mode 1, before the update request is armed, or of an `OTA_ACTIVATE` mode 1, whose reset installs the marked image and arms nothing, or of a `RESET` mode 0 after this session's `OTA_ACTIVATE` mode 0, whose reset installs the same way | shares the stop budget |
| `shutdown` | straight after `before_update`, or alone for a `RESET` mode 0 that installs nothing | **10 ms** with `before_update`, not measured |
| `after_update` | once, at the end of `startup()`, straight after `init` returned `TFW_OK`, on a trial boot only; see [after_update](#after_update) | 20 ms with `init` |
| `evidence` | only while RUNNING, from the command dispatcher, once per alias certificate minted, never for `ATTEST_CSR`, which signs the value the mint kept | **10 ms**, not measured |

**Why `evidence` is not measured.** It runs inside a command, between the
request and its reply, so the receive ring is not being drained: 10 ms is the
host's to wait for, not the ring's to absorb. The application should hand back
bytes it already holds, a hash it keeps current in `run`, rather than compute
one here. Its output goes through a copy, so a refusal that wrote half of
`out` leaves the claim the firmware measurement (in claims layout version 3,
the `app` layer 32 zero bytes).

**Why 2 ms.** At 115 200 baud a byte arrives every 87 µs, and the default receive
ring (`TFW_UART_RX_RING`, 64 in `src/hal/avr/uart_ring.h`) holds 63 bytes, so it
overflows about 5.5 ms after the superloop stops draining it. A board may set a
smaller or larger ring in its `board_profile.h`: the ATmega328P's holds 31
bytes (about 2.7 ms), the ATtiny85's 15, the mps2 models' 127. A request frame is up to 70 bytes. The millisecond tick makes a measured
2 ms anything below 3 ms real time, which leaves the transport half the ring.
The scheduler's resolution is also 1 ms, so a 2 ms `run` can delay a scheduled
pin edge by up to 2 ms. A board with a slower link or no scheduler can raise
the knob.

**Overruns are counted, not enforced.** The runner reads the tick before and
after `run`. If the difference is more than the budget it adds one to a
16-bit counter that saturates. Nothing else happens. Enforcement would need
preemption or a watchdog reset, and both are worse than a slow superloop.

**What each hook may do.**

| | `init` | `run` | `before_update`, `shutdown` |
|---|---|---|---|
| HAL GPIO, ADC, PWM, bus, EEPROM | yes | yes | yes |
| `tfw_app_config_read` | yes | yes | yes |
| `tfw_app_config_write` | yes, sparingly | one or two bytes per pass | yes, within budget |
| `tfw_hal_delay_us` | bus bit-banging only | bus bit-banging only, within budget | bus bit-banging only |
| wait on `tfw_hal_millis` | no, it does not advance | no; keep state and return | no |
| the UART, the transport, the wire | never | never | never |
| `tfw_hal_reset`, `tfw_hal_irq_enable` | never | never | never |
| crypto provider, identity, boot handoff | never | never | never |

An AVR EEPROM write takes about 3.4 ms per byte, so a multi-byte
`tfw_app_config_write` breaks the run budget. Write in `init`, or one byte per
pass.

Shutdown is best effort. It is not called on power loss, brown-out, a
watchdog reset, a crash or a hook that never returns. An application whose
outputs must be safe across those makes their reset state the safe state;
`shutdown` is for state that can only be tidied by running code.

## Error semantics

`tfw_app_runner_state()` returns one of these. APP_INFO puts them on the wire
as its first byte, so they extend and never renumber.

| Value | State | Entered when |
|---|---|---|
| 0 | IDLE | before `tfw_app_runner_start` |
| 1 | RUNNING | `init` returned `TFW_OK` |
| 2 | FAILED | `init` returned anything else |
| 3 | UNSUPPORTED | the descriptor check failed; `init` was not called |
| 4 | STOPPED | the stop hooks ran |

The descriptor check fails, in this order, when:

1. `magic` is not `TFW_APP_MAGIC`;
2. `abi` is not this firmware's `TFW_APP_ABI`;
3. `name` is empty or fills its field with no NUL, or `profile` fills its
   field with no NUL;
4. `required_caps` has a bit `TFW_FEATURE_BITMAP` lacks;
5. `ota_slots` is more than the image's update path serves
   (`tfw_update_slots()`): `TFW_OTA_SLOTS` where tfw-boot serves one (2 where
   the board is built with two slots, else 1), 2 on ESP32 (ESP-IDF's ota_0 and ota_1, answered by `src/hal/esp32/hal_ota.c`),
   0 on a board with neither;
6. `TFW_APP_CONFIG_BASE + config_len` exceeds `TFW_EEPROM_SIZE`.

FAILED and UNSUPPORTED both mean firmware-only mode. The firmware answers
every command, attests and accepts an update as if no application were
linked. On the trial boot of a newly installed image (boot_state TRIAL) it
does not serve on: `tfw_ota_trial_after_init()` (`src/core/ota_trial.c`)
resets into `tfw-boot` at once, which rolls back to the previous image, and
`tfw_app_after_update` is not asked (open question 1, decided A; see
[after_update](#after_update)). The pins the application configured before
failing stay as it left them; an `init` that fails puts its outputs back to
safe first.

`tfw_app_config_read` and `tfw_app_config_write` return `TFW_ERR_RANGE` when
`off + len` exceeds `config_len` or `TFW_APP_CONFIG_BASE + off + len` passes
the end of the EEPROM; `TFW_OK` for `len == 0`, with no EEPROM access; and
otherwise whatever the HAL's EEPROM call returned. They work in any state, so
a FAILED application's configuration is still readable by a later image. They
behave the same on an image that links the Ethernet network block: the region
starts above it, so no span within `config_len` reaches it.

`TFW_APP_STATIC_CHECK` turns checks 4 and 5 into compile errors where the
application uses it. The runtime check still runs. It is the one that holds
for an application that skipped the macro.

### after_update

Called once on the one trial boot of a newly installed image (`boot_state`
`TRIAL`, decision 9 of
[the OTA ADR](../ota/adr-ota-image-format-and-trust.md)), after `init`
returned `TFW_OK` and before anything is served. `startup()` calls
`tfw_ota_trial_after_init()` straight after the runner's start; in `TRIAL` it
asks `tfw_app_runner_after_update()`, which calls the hook only while the
application is RUNNING. It needs no RAM of its own: the trial's `armed` flag
already says `TRIAL`.

- `TFW_OK` confirms nothing. The trial runs on to its deadline, and the
  control plane's `OTA_CONFIRM`, after attestation, is what confirms the
  image. A device-local confirm is gone (ADR decision 9).
- Anything else ends the trial at once, as failed: the firmware resets into
  `tfw-boot`, which finds `TRIAL` with no confirm request and rolls back to
  the previous image. Recovery is another OTA round.
- Not called on any boot that is not a trial, nor on a board without the
  trial. When `init` refused, or the descriptor failed its checks, the trial
  ends at once without asking it, by the same reset (open question 1, decided
  A). On a boot that is not a trial a failed `init` resets nothing and the
  firmware serves on. On a board without the trial,
  `src/core/ota_trial_none.c` is linked and asks nothing. The trial is linked
  where tfw-boot runs two slots (`BOOT_AB=1`: the ATmega2560, and the MPS2
  boards' A/B builds) and on the ESP32 (`ARCH_OTA_SRCS`), selected in
  `mk/firmware.mk`.

## Configuration

**Build time** is the application's own business: its headers, and
`APP_CFLAGS` in its `app.mk` for defines. The firmware's knobs in `config.h`
and the board profile are the firmware's, and an application does not
override them.

**Run time** is a region of EEPROM:
`[TFW_APP_CONFIG_BASE, TFW_APP_CONFIG_BASE + config_len)`.
`TFW_APP_CONFIG_BASE` is `TFW_NETCFG_ADDR + TFW_NETCFG_LEN` (`0x160`, 352), the
first byte above the network block. `[0x000, 0x140)` is the bootloader's, which
`EEPROM_WRITE` refuses to touch, and `[0x140, 0x160)` is the network block,
reserved on every image, Ethernet or not, so there is one map (#640). A host writes the
region with `EEPROM_WRITE`, at the absolute addresses, so no command is new.
The region is the application's by declaration only. A host that keeps other
data in EEPROM keeps it outside the region.

The space is the board's EEPROM less 352 bytes: 160 on the ATtiny85, 672 on
the 1 KiB boards (ATmega328P, ATmega32U4), 3 744 on the 4 KiB boards
(ATmega2560). A board with no EEPROM (`TFW_EEPROM_SIZE` 0) has none.

## Persistence

The region survives a reset and a firmware update, because tfw-boot writes
flash, not EEPROM. A new application version reads the old version's bytes.
The application versions its own layout, typically with a first byte, and
treats erased EEPROM (every byte `0xFF`) as unconfigured. The runner keeps no
state across a reset: the state and the overrun counter start again at IDLE
and 0.

Nothing secret goes in the region. Any host with wire access can read it.

## Build

`mk/app.mk`, included before the host and firmware rules:

- With `APP_DIR` empty, `APP_RUNNER_SRCS` is `src/core/app_runner_none.c`, no
  application object is linked, and every output path and image size is what
  it was.
- With `APP_DIR` set, `APP_RUNNER_SRCS` is `src/core/app_runner.c`.
- With `APP_DIR` set, it includes `$(APP_DIR)/app.mk`. That file sets
  `APP_NAME` (lower-case letters, digits and `-`, at most 15 characters) and
  `APP_SRCS` (paths relative to `APP_DIR`), and may set `APP_CFLAGS`. The
  build fails if `app.mk` is missing, `APP_NAME` is malformed or `APP_SRCS` is
  empty.
- Firmware objects for the application go to `$(FW_DIR)/app/`, and the
  image to `build/<board>/<variant>/`, whose variant name carries
  `-app-<name>`. The host simulator is
  `build/host/tfwsim-app-<name>`.
- The application compiles with the firmware's warning set and `-Werror`, the
  architecture's machine and optimisation flags, the tier's feature defines,
  and its own `APP_CFLAGS`, so `TFW_FEATURE_BITMAP` reads the same in the
  application as in the firmware.
- `-ffile-prefix-map=<APP_DIR>=app` strips where the application was checked
  out, and `-frandom-seed` is the file name, as for the firmware. The same
  firmware commit, application commit, board and tier give the same image.
- `size-check` counts the application against the board's flash and RAM
  budgets. The ATtiny85 has about 700 bytes of flash and 80 bytes of RAM to
  spare.

## Test strategy

| Test | Proves |
|---|---|
| `test_app` | hook order, including both stop paths through a real `RESET` command and the install reset `OTA_ACTIVATE` mode 1 asks for; a failing `init` leaves FAILED with no later call; each descriptor check gives UNSUPPORTED with `init` never called; overruns are counted and saturate; config read and write stay inside the region; APP_INFO reports the runner and the descriptor as written, a refused one included, and takes no payload |
| `test_app_none` | the default links with the empty runner and no application, no hook or descriptor is needed, the runner stays IDLE and a `RESET` still resets, and APP_INFO answers `TFW_ERR_UNKNOWN_CMD` |
| `test_app_example` | the example under `test/app/example`, compiled with the application flags, links into the host library and toggles its pin on time, and APP_INFO reports it byte for byte |
| `test_ota_stage` (`before_update`) | `OTA_ACTIVATE` mode 1 on a staged image calls `before_update` then `shutdown` once its reply drains, and mode 0 stops nothing |
| `test_ota_stage` (`RESET` after mode 0) | a `RESET` mode 0 after `OTA_ACTIVATE` mode 0 calls `before_update` then `shutdown`; with nothing marked, or ended and not activated, only `shutdown`; a later `OTA_BEGIN`, a failed stage and a failed second activation clear it |
| `make app-sdk-check` | the example copied to a temporary directory outside the tree builds `tfwsim` with `APP_DIR` and runs it; so does the example as the last release published it, the snapshot under `test/app/release-<tag>/` (the tag in its `RELEASE`, renewed at each release as its `README.md` says), built first: a snapshot that fails names its release and is never edited to pass, as the failure means the application interface broke for that release; `scripts/test_app_mk.py` fails if the snapshot is missing or empty, or if the check stops building it |
| `make app-firmware-check` | a copy at a fixed path under `build/`, refreshed on every run, builds a firmware image for `BOARD`, through the size gate |
| `make app-header-check`, run by `host-test` | every header in `include/tfw/` compiles as the whole of a translation unit, included twice, against every board under `boards/`, under each flag set an application is built with, read for that board from the builds' own variables: `APP_FW_CFLAGS` (`mk/firmware.mk`) on every board, `APP_HOST_BASE_CFLAGS` (`mk/host.mk`) on `HOST_BOARD`, and on an ESP32 board `ESP_APP_CFLAGS` (`mk/arch/esp32-targets.mk`) with the directories `mk/arch/esp32/main/CMakeLists.txt` adds; machine, code-generation and optimisation flags are dropped so host gcc parses every set (`make app-header-sets BOARD=<b>` prints them); a header that needs another included first fails, `src/core/app_runner.h` cannot be reached by `core/` or `src/core/` under any set, and no header of a HAL directory or of `test/mock/` but `hal_types.h` can be reached by its bare name under any set |
| `make app-header-check-selftest`, in the `security` stage | the gate fails on a planted header that needs `<stddef.h>` from its includer, and names it; and on a planted public header that includes a private header planted under `src/core/`, by each of `core/`, `src/core/` and its bare name, under every set (fw and host on `HOST_BOARD`, fw and esp on `esp32-qemu`), naming the set; and on a HAL-private header planted on an application's include path (`cm_regs.h`, `hal_early.h`, `hal_esp32.h`), under every set, naming the header and the set |
| `make tfwsim`, `make verify-vectors`, the SDK suite | the default image is unchanged on the wire, and the APP_INFO vectors agree in C and Go |
| `make sdk-test` | `Device.AppInfo` decodes what `tfwsim-app-heartbeat` sends, and the default `tfwsim` answers `TFW_ERR_UNKNOWN_CMD` |
| `test_app`, `test_app_none`, `test_app_example` (evidence) | a running application's evidence comes back through a copy; a failed, stopped or refused one is never asked; the empty runner supplies none; the example supplies `0xE0..0xFF` |
| `test_uccs`, `test_alias`, `test_csr` (evidence) | claim 273 is byte for byte `TFWV_APPEV_WITH_UCCS` with an application's evidence and `TFWV_APPEV_WITHOUT_UCCS` without, on every certificate page and in the signed `ATTEST_CSR` request |
| `ApplicationEvidence` tests, `sdk/go` | the Go decoder returns the 32 bytes from both vectors and refuses a claims set of any other shape with an `*EvidenceError` |
| `make sdk-test`, `tfwctl` E2E | `tfwctl -json attest-cert` against `tfwsim-atecc608a-app-heartbeat` prints the example's 32 bytes as `app_evidence`, the certificate carries them in 273 and verifies under the DeviceID, and `ATTEST`'s `FWHash` stays the firmware's; against `tfwsim-atecc608a`, 273 is the firmware hash |

The call-recording application, `test/mock/app_mock.c`, is linked into every
unit test through `HOST_LIB_SRCS`. Each suite that links an application of its
own filters it out. Its symbols are strong: a suite that links two
applications fails to link, which is the contract.

## Row status

The `application-sdk` row of [SPEC.md](../SPEC.md), and the contract this
document adds to it, requirement by requirement. Done: in the code and pinned
by a test. Code is a file and the symbol in it; tests are a file and a test
name, under `test/unit/` unless a path is given.

| Requirement | Status | Implemented at | Proved by |
|---|---|---|---|
| Descriptor: name, version, device profile, required capabilities, OTA slots, configuration length; checked before `init` | done | `tfw_app_descriptor_t` in `include/tfw/app.h`; `descriptor_ok` in `src/core/app_runner.c` | `test_app.c`: `test_a_wrong_magic_is_refused`, `test_a_newer_abi_is_refused`, `test_an_empty_name_is_refused`, `test_a_profile_with_no_terminator_is_refused`, `test_a_capability_this_image_lacks_is_refused`, `test_configuration_past_the_end_of_the_eeprom_is_refused`; `test_app_example.c`: `test_the_example_names_itself` |
| Hook `init`, once, before interrupts; a refused `init` or descriptor ends a trial at once (open question 1) | done | `tfw_app_runner_start` in `src/core/app_runner.c`, from `startup()` in `src/main.c`; `tfw_ota_trial_after_init` in `src/core/ota_trial.c` | `test_app.c`: `test_start_calls_init_and_poll_calls_run`, `test_a_failing_init_leaves_the_application_failed_and_uncalled`; `test_ota_trial.c`: `test_a_failed_init_ends_the_trial_at_once`, `test_an_unsupported_descriptor_ends_the_trial_at_once`, `test_outside_a_trial_a_failed_init_serves_on` |
| Hook `run`, every pass, overruns of `TFW_APP_RUN_BUDGET_MS` counted and not enforced | done | `tfw_app_runner_poll` in `src/core/app_runner.c`, from the superloop in `src/main.c` | `test_app.c`: `test_run_is_given_the_time_of_the_pass`, `test_a_run_over_the_budget_is_counted_and_not_stopped`, `test_the_overrun_count_saturates` |
| Hook `shutdown`, before a commanded reset, once | done | `tfw_app_runner_stop` in `src/core/app_runner.c`, from `tfw_sys_poll()` in `src/caps/sys.c` | `test_app.c`: `test_reset_stops_the_application_and_resets_the_device`, `test_a_stopped_application_is_not_run_or_stopped_again` |
| Hook `before_update`: `RESET` mode 1, `OTA_ACTIVATE` mode 1, `RESET` mode 0 after `OTA_ACTIVATE` mode 0 | done | `tfw_app_runner_stop` in `src/core/app_runner.c`; `tfw_sys_reset_soon()` in `src/caps/sys.c`, called from `src/core/ota_activate.c`; `tfw_stage_install_pending()` in `src/core/ota_stage.c`, asked by `tfw_sys_poll()` | `test_app.c`: `test_reset_to_bootloader_calls_before_update_then_shutdown`, `test_an_install_reset_calls_before_update_then_shutdown`; `test_ota_stage.c`: `test_activate_tells_the_application_of_the_update_it_resets_into`, `test_a_reset_after_activate_mode_0_is_an_update`, `test_a_reset_with_nothing_marked_only_shuts_down`, `test_a_failed_activate_clears_the_install`; `test_none_variants.c`: `test_stage_install_pending_is_zero` |
| Hook `after_update`, once on a trial boot after `init`; a refusal ends the trial, `TFW_OK` confirms nothing | done | declared in `include/tfw/app.h`; `tfw_ota_trial_after_init()` in `src/core/ota_trial.c`, which resets through `tfw_hal_reset()`; `tfw_app_runner_after_update()` in `src/core/app_runner.c`; `src/core/ota_trial_none.c` where the trial is not linked | `test_ota_trial.c`: `test_an_accepted_after_update_leaves_the_trial_running`, `test_a_refused_after_update_ends_the_trial_at_once`, `test_outside_a_trial_after_update_is_not_asked`; `test_app.c`: `test_a_running_application_answers_the_trial`, `test_a_running_application_can_refuse_the_trial`, `test_an_application_that_is_not_running_is_not_asked_by_the_trial`; `test_app_none.c`: `test_the_empty_runner_never_refuses_a_trial`; `test_none_standins.c`: `test_ota_trial_after_init_returns` |
| Configuration: the EEPROM region from `TFW_APP_CONFIG_BASE`, bounded by `config_len` | done | `TFW_APP_CONFIG_BASE` in `include/tfw/app.h`; `tfw_app_config_read` and `tfw_app_config_write` in `src/core/app_runner.c` | `test_app.c`: `test_configuration_lands_after_the_boot_block`, `test_a_config_write_never_touches_the_network_block`, `test_configuration_past_the_declared_length_is_out_of_range`, `test_an_empty_access_at_the_end_is_allowed_and_past_it_is_not`; `test_app_state_wire.c`: `test_a_config_write_the_eeprom_refuses_returns_the_eeprom_status` |
| Evidence claims: 32 bytes in claim 273 of the alias certificate and `ATTEST_CSR`, the application's, or the firmware hash when none supplies any. Claims layout version 3 has an `app` layer only in an image that links an application, 32 zero bytes when that application supplies none; in an image that links none, `ApplicationEvidence` returns an `*EvidenceError` | done | `tfw_app_runner_evidence` in `src/core/app_runner.c`, called from `src/caps/attest.c` and `src/caps/alias_tmpl_v3.c`; `CLAIM_MEASUREMENTS` in `src/caps/uccs.c` and `src/caps/uccs_v3.c`; `src/caps/csr.c`; `ApplicationEvidence` in `sdk/go/appevidence.go`; vectors `TFWV_APPEV_WITH_UCCS` and `TFWV_APPEV_WITHOUT_UCCS` in `testdata/vectors.h` | `test_uccs.c`: `test_application_evidence_is_the_bytes_the_with_vector_pins`, `test_no_application_evidence_is_the_bytes_the_without_vector_pins`; `test_alias.c`: `test_a_running_applications_evidence_is_the_claim_every_page_carries`; `test_csr.c`: `test_a_running_applications_evidence_is_what_the_request_signs`; `test_csr_v3.c`: `test_an_application_with_no_evidence_is_a_zero_layer`; `test_app.c`: `test_a_failed_application_is_not_asked_for_evidence`; `sdk/go/appevidence_test.go`: `TestApplicationEvidenceWithTheClaim`, `TestApplicationEvidenceWithoutTheClaim`, `TestApplicationEvidenceOnVersion3`; `sdk/go/cmd/tfwctl/e2e_dice_test.go`: `TestE2EAttestCertCarriesTheApplicationsEvidence` |
| OTA slots the images use | done | `TFW_APP_OTA_*` in `include/tfw/app.h`; checked by `descriptor_ok` in `src/core/app_runner.c` and at compile time by `TFW_APP_STATIC_CHECK` in `include/tfw/app.h`; the count, `OTA_SLOT_DEFS` in `mk/firmware.mk` | `test_app.c`: `test_more_update_slots_than_the_board_has_are_refused`, `test_the_slots_the_board_has_are_accepted`; `test_sys_store.c`: `test_an_application_on_a_store_image_keeps_its_update_slots`; `scripts/test_app_static_check.py`: `test_slots_the_board_has_compile`, `test_more_slots_than_the_board_has_is_a_compile_error` |
| APP_INFO (0x06) reports the descriptor and the runner state | done | `tfw_app_cmd_info` in `src/core/app_runner.c`, in the table in `src/core/commands.def` when an application is linked | `test_app.c`: `test_app_info_reports_the_runner_and_the_descriptor`, `test_app_info_reports_a_refused_descriptor_as_written`, `test_app_info_takes_no_payload`; `test_app_example.c`: `test_app_info_reports_the_example`; `sdk/go/appinfo_test.go`: `TestAppInfoParsesTheExample`; `sdk/go/cmd/tfwctl/e2e_app_test.go`: `TestFirmwareAppReportsItsApplication` |
| No application: no application logic, the image and wire as before | done | `src/core/app_runner_none.c`, selected by `APP_RUNNER_SRCS` in `mk/app.mk` | `test_app_none.c`: `test_the_empty_runner_stays_idle`, `test_app_info_is_unknown_without_an_application`; `sdk/go/cmd/tfwctl/e2e_app_test.go`: `TestFirmwareAppIsAnUnknownCommandWithoutAnApplication` |
| APP_CMD (0x07): the application's sub-ops, the three refusals, `APP_COMMANDS` in app.mk | done | `tfw_app_cmd_command` in `src/core/app_runner.c`, in the table in `src/core/commands.def`; the stand-in `tfw_app_command` in `src/core/app_cmd_none.c`, linked unless `APP_COMMANDS := yes` (`APP_CMD_SRCS` in `mk/app.mk`, which refuses any other value); the example's sub-op `0x00` in `test/app/example/example.c`; the host side `Device.AppCommand` in `sdk/go/commands.go` and `tfwctl app-cmd` | `test_app_cmd.c`: `test_a_running_application_gets_the_op_and_args_and_answers`, `test_the_hooks_refusal_is_the_answer`, `test_an_empty_request_is_bad_argc_and_calls_nothing`, `test_the_largest_request_is_admitted`, `test_an_application_not_started_is_bad_state`, `test_an_application_whose_init_failed_is_bad_state`, `test_a_refused_descriptor_is_bad_state`, `test_a_stopped_application_is_bad_state`, `test_a_call_over_the_budget_counts_one_overrun`, `test_session_ok_follows_the_auth_gate`; `test_app_cmd_gate.c`: `test_a_running_application_gets_app_cmd_with_the_gate_closed`; `test_app_cmd_none.c`: `test_op_00_is_unsupported`, `test_op_ff_is_unsupported`, `test_an_empty_request_is_bad_argc`; `test_app_example.c`: `test_the_blink_count_answers_the_toggles_so_far`, `test_the_blink_count_refuses_a_trailing_byte`, `test_an_op_the_example_does_not_define_is_unsupported`, `test_the_blink_count_needs_a_running_heartbeat`; `test_app_none.c`: `test_app_cmd_is_unknown_without_an_application`; `scripts/test_app_mk.py`: `test_app_commands_other_than_yes_refused`, `test_app_commands_yes_accepted`, `test_commands_turned_on_relinks`, `test_commands_turned_off_relinks`; `sdk/go/appcmd_test.go`: `TestAppCommandSendsTheOpThenTheArgs`, `TestAppCommandReturnsTheDeviceRefusals`; `sdk/go/cmd/tfwctl/main_test.go`: `TestAppCmdSendsTheFrameItNames` |
| APP_CMD is serial only, not on the Ethernet allow-list | done | `tfw_link_admits()` in `src/proto/link_eth.c` leaves `TFW_CMD_APP_CMD` off the list; `tfw_link_admits()` in `src/proto/link_serial.c` admits every command | `test_link_eth.c`: `test_ethernet_admits_the_enrolment_attestation_and_ota_commands_and_nothing_else` (asserts `tfw_link_admits(TFW_CMD_APP_CMD)` is 0), `test_serial_admits_every_command` |
| Inherits the TCB, attestation, OTA and boot and re-implements none: public headers only, no `-Isrc` (invariant 6) | done | `-Iinclude -I$(APP_HAL_DIR) -I$(BOARD_DIR)` in `APP_FW_CFLAGS`, `mk/firmware.mk`; `APP_HAL_DIR` holds `hal_types.h` alone | `make app-header-check` and `make app-header-check-selftest` (`mk/app.mk`) |
| Onboarding by device profile | moved | to the SPEC row `device-onboarding`; this row keeps its device side, `profile` in the descriptor (`include/tfw/app.h`) reported by APP_INFO (`tfw_app_cmd_info`), which the APP_INFO row above proves | `test_app.c`: `test_app_info_reports_the_runner_and_the_descriptor`; `sdk/go/appinfo_test.go`: `TestAppInfoParsesTheExample` |
| One application per image, no dynamic loading | done | one `APP_DIR` in `mk/app.mk`; strong hook symbols, no weak default (`include/tfw/app.h`) | `make app-link-check` (`mk/app.mk`): the example linked beside `test/mock/app_mock.c` must fail on a multiple definition of a `tfw_app_` hook; `test_app_example.c` links exactly one application (the mock filtered out) |
| The runner is the only caller of a hook (invariant 1) | done | no other file of `src/` names a hook; the stand-in `src/core/app_cmd_none.c` defines `tfw_app_command` and calls none | `make app-link-check` fails on a hook named in any other file of `src/`; `make app-link-check-selftest` plants a call in `main.c` and sees it named; `test_app.c`: `test_a_stopped_application_is_not_run_or_stopped_again` proves the order |
| Builds against a released SDK version | done | the interface first released in `v0.4.0-alpha` (`CHANGELOG.md`); `abi` checked at boot | `make app-sdk-check` (`mk/app.mk`), the example and the example of the last release (`test/app/release-<tag>/`) built from outside the tree and run on tfwsim, in `make integration-test-host` (`IT_GATES` in `mk/stages.mk`); `test_app.c`: `test_a_newer_abi_is_refused` |
| Board-independent: board as data at build time, any board the framework supports | done | `make firmware APP_DIR=<path> BOARD=<b>` (`APP_FW_OBJS` and `APP_FW_CFLAGS` in `mk/firmware.mk`) on AVR and Cortex-M; on an ESP32 board `make esp32-build APP_DIR=<path>` hands ESP-IDF the application's sources and flags (`ESP_APP_SRCS` and `ESP_APP_CFLAGS` in `mk/arch/esp32-targets.mk`), an object library of its own in `mk/arch/esp32/main/CMakeLists.txt` | `make app-firmware-check` (`mk/app.mk`), which fails unless the image holds one of the application's symbols, in the `build` stage for `BOARD=atmega2560` and `BOARD=mps2-an505` (`mk/stages.mk`), and for `BOARD=esp32p4-poe` by the `esp32-build` rule (`ESP_APP_EXAMPLE` in `mk/arch/esp32-targets.mk`) in CI's ESP32 Build job; `BOARD=esp32-qemu`: `make esp32-qemu-test` builds the example's esp32c3 image and boots it once, `wirecheck -app-name heartbeat` requiring APP_INFO to name it running (`test/integration/esp32/qemu_test.py`); `make app-header-check` against every board |
| The same firmware, application, board and tier give the same image | done | `$(APP_PREFIX_MAP)` in `APP_FW_CFLAGS` and `-frandom-seed` on each application object, `mk/firmware.mk` | `make reproducible-check APP_DIR=test/app/example BOARD=atmega2560` (`mk/firmware.mk`, through `scripts/repro_build.py --app-dir`), in the `build` stage (`mk/stages.mk`), beside the one without `APP_DIR`; `scripts/test_repro_build.py`: `test_an_application_in_the_tree_is_the_committed_one_in_each_copy`, `test_an_application_outside_the_tree_is_one_directory_for_both` |

### The HAL path and the slot count

- **No HAL directory is on an application's path** (invariant 6). Each HAL
  directory has an `app/` directory whose one file, `hal_types.h`, includes
  the architecture's. `APP_FW_CFLAGS` (`mk/firmware.mk`) and the ESP32 flags
  (`mk/arch/esp32-targets.mk`, `mk/arch/esp32/main/CMakeLists.txt`) name
  `src/hal/<arch>/app`, and the host's (`mk/host.mk`) name `test/mock/app`.
  A header added to an `app/` directory becomes reachable by an application,
  and `make app-header-check` refuses it.
- **Two slots where two are built** (the check of `ota_slots`).
  `mk/firmware.mk` gives the firmware and the application `TFW_OTA_SLOTS=2`
  with `BOOT_AB=1`: the ATmega2560, and an MPS2 board built with it. No
  profile of such a board repeats it; an ESP32 board, whose slots are
  ESP-IDF's, sets it in its `board_profile.h`.

### What is not in this row

- **Onboarding by profile.** The `profile` string reaches
  go-trusted-platform's enrolment through its `device-onboarding` seam. That
  row is go-trusted-platform's.
- **Pin reservation.**
  [adr-application-pin-reservation.md](adr-application-pin-reservation.md) is
  proposed, not a requirement of the row. It changes the wire, with vectors,
  so it waits on an owner decision, and there is no code until then
  ([architecture.md](architecture.md#what-it-does-not-do)).
- **Application wire commands** are in the row: APP_CMD (`0x07`), accepted in
  [adr-application-wire-commands.md](adr-application-wire-commands.md), with
  both sides on `main` (the two APP_CMD rows above).

`esp32-qemu-test` runs on a push to main, in the merge queue for a change to
an ESP32 path, and on the schedule, never on a pull request (the
`esp32-qemu-test` job in `.github/workflows/ci.yml`).

## Open questions

### 1. Does a failed `init` in `TRIAL` end the trial at once?

**Decided: A, end the trial at once.** `tfw_ota_trial_after_init()` resets
into `tfw-boot` when the trial is armed and the application is FAILED or
UNSUPPORTED, the same path a refused `after_update` takes (`src/core/ota_trial.c`;
`test_ota_trial.c`: `test_a_failed_init_ends_the_trial_at_once`,
`test_an_unsupported_descriptor_ends_the_trial_at_once`,
`test_outside_a_trial_a_failed_init_serves_on`).

Decision 9 of [the OTA ADR](../ota/adr-ota-image-format-and-trust.md) says
the new image "runs `init` and `tfw_app_after_update`. If both return
`TFW_OK`, it opens its connection and reports", and that
"`tfw_app_after_update` refusing ends the trial at once, as failed". It names
no arrow for a failed `init`.

Why A: it is the reading closest to "if both return `TFW_OK`", it takes the
one reset path the trial already has, and it costs no command id, status
code, wire vector or RAM byte: `armed` and the runner's state already say
both facts. An image whose application cannot start can never be confirmed,
and recovery starts at once, not at the trial deadline
(`TFW_OTA_TRIAL_TIMEOUT_S`, 60 s on every board that sets it). The cost: the
control plane loses the trial's window to read `APP_INFO` before the
rollback.

Rejected:

- **B. Run to the deadline.** The control plane decides from `APP_INFO`'s
  FAILED state not to confirm. It keeps the diagnostic window, and leaves the
  "both return `TFW_OK`" condition to the control plane rather than the
  device.
- **C. Run to the deadline, but refuse the confirm.** `OTA_CONFIRM` answers
  `TFW_ERR_BAD_STATE` while the application is FAILED. It keeps the window and
  holds the condition on the device, at the cost of a new refusal in
  `OTA_CONFIRM`'s handler and its tests.
