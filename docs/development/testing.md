# Testing

> **Status: NORMATIVE** · Scope: `make ci`, `make bench-check` · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

How this firmware is tested, what each tier can and cannot catch, and why the
tiers are separate.

Everything the gate runs needs **no hardware attached**. A bench Arduino is for
bring-up and for `make hw-test` (below), never for a gate.

## The three tiers

| Tier | Target | Runs | What only it can catch |
|---|---|---|---|
| 1 — unit | `make host-test` | x86-64, mock HAL | logic: framing, dispatch, bounds, the scheduler's rollover |
| 2 — emulated | `make integration-test-simavr` | the real `.elf` under simavr | register-level behaviour: baud divisor, interrupt vectors, peripheral bring-up order, tick rate |
| 2 — emulated, Cortex-M | `make integration-test-cortex-m`, `make integration-test-cortex-m-wire` | the real tfw-boot and application images under QEMU `mps2-an505` and `mps2-an500` | the Cortex-M port's vector table, reset and handoff; tfw-boot's P-256 verify refusing a tampered image and a foreign key on a 32-bit core |
| 3 — integrity | `make lint size-check reproducible-check` | the build itself | drift: flash/SRAM budgets, byte-for-byte reproducibility, a preprocessor conditional outside its exempt places |
| 4 — cost (not a gate) | `make bench-check` | the real `.elf` under simavr | drift in TIME: cycles per decoded byte, per scheduler sweep, per tick interrupt, and the round-trip latency |

`make ci` runs tiers 1 to 3 plus the sanitizers and the Go SDK suite. **Tier 4
is run deliberately and gates nothing** — see `performance.md` for why, and for
the numbers. The Cortex-M rows of tier 2 are not in `make ci`. CI's `cortex-m` job runs
them as their own steps, `make integration-test-cortex-m (toolchain image)` and
`make integration-test-cortex-m-wire (toolchain image)`, after building each
board's two images (`building.md`, Cortex-M).

## The five CI stages

The gate is grouped into the five stages of handbook ci-standard.md §1
(`mk/stages.mk`; the full list of gates per stage is in `building.md`).
`make ci` runs the first four in this order: `build`, `test`,
`integration-test-host` (the integration-test stage's gates, on this host) and
`security`. `make deps-check` is run on its own.

| Stage | Holds |
|---|---|
| `make build` | tier 3's budgets and reproducibility: every image at every tier, the bootloader, tfwsim, the SDK |
| `make test` | tier 1: `host-test`, `boot-test`, `board-sweep`, `coverage`, `test-asan-host-1`, `test-asan-host-2`, `test-asan-boot`, `verify-vectors`, `xkms-coverage`, `sdk-coverage`, `scripts-test` |
| `make integration-test` | tier 2 and the cross-implementation suite, `integration-test-host` in the integration image: `integration-test-simavr`, `integration-test-boot`, `sdk-test`, `app-sdk-check`, `xkms-test`, `xkms-test-v1`, `xkms-e2e-soft` |
| `make security` | tier 3's `lint`, plus gosec, govulncheck, golangci-lint, go mod verify, the secrets scan, vendored hashes and releasability |
| `make deps-check` | no toolchain pin or Go require behind its latest release without a written reason |

All five run in the devcontainer, `build/docker/devcontainer/Dockerfile`:
integration-test in its `integration` stage, the other four in `toolchain`.
A stage whose tool is missing fails and names it. It never skips. CI splits
`make test` into six duration-balanced legs of its Unit job, `make
test-shard-N`, beside the sdk/go race suite, which
together run each of its gates once (`building.md`, The gate).

## Tier 1 — host unit tests

`src/proto`, `src/core`, `src/caps` and `boards/*/board.c` compile for x86-64
against `test/mock/hal_mock.c` and link with Unity. One binary per test file, so
a segfault in one suite cannot take the others' results with it.

The mock is what makes timing testable: `tfw_mock_set_millis()` and
`tfw_mock_advance()` turn the scheduler's 49.7-day rollover into a two-line
test, and the `tfw_mock_*_fails()` setters (`tfw_mock_bus_fails()`, for
example) reach error branches a real peripheral would only produce
intermittently.

`make coverage` holds the C sources it measures to 90 % (`coverage.md`).
`src/hal/avr/` is **excluded on purpose** — a number counting code x86 cannot execute would not mean anything.

`make test-asan` reruns the same suites under AddressSanitizer and UBSan. The
codec is pointer-heavy parser code reached from untrusted bytes, so it gets its
own gate rather than riding along.

`test_random_bytes_never_overrun_or_wedge_the_framer` (`test/unit/test_frame.c`)
feeds the framer ten million random bytes. It must never overrun, wedge or
report a frame that was not there.

Each board's pin table has its own test, `test/unit/test_board_<board>.c`.
`test_board_328p.c` asserts the ATmega328P's against the datasheet: a wrong port
bit is otherwise found only by wiring up a board and seeing the wrong LED light.

## Tier 2 — the real image under simavr

`test/integration/simavr/harness.c` loads `build/atmega328p/atecc608a/trusted-firmware.elf`
— the same file `make flash` sends to the part — into an emulated ATmega328P
through the `libsimavr` C API, and drives it over the emulated USART by
attaching to `AVR_IOCTL_UART_GETIRQ('0')`.

It is the firmware, not a model of it. The harness shares `src/proto/crc16.c`
with the device so it can build the frames it sends. The per-byte fold itself
is the one thing it does **not** share: the harness links the portable
`src/proto/crc16_update.c` to compute the CRCs it sends and checks, while the
device links the fast `src/hal/avr/hal_crc16.c` — the golden check value
holding on both is what makes that safe. Everything else it asserts about comes
back from emulated silicon.

What it checks:

- the firmware transmits at all on boot
- `PING` round-trips, returns `TFW_OK` and echoes its payload
- `CAPS` answers, reports protocol major 2 and the 328P's 22 pins
- `SYS_INFO` answers with its 15-byte reply, no framing errors and a non-zero
  free RAM
- the millisecond tick ISR is **running at ~1 kHz** — the CTC divisor is wrong
  on x86 by construction, so only this tier sees it
- `PIN_MODE` + `DIGITAL_WRITE` on pin 13, read back **from the real PORT
  register** rather than from the reply
- an unprovisioned device answers `ATTEST` with `TFW_ERR_NOT_PROVISIONED`
- `ANALOG_READ` returns a converted ADC value
- `SPI_XFER` returns its readback, and the device still answers after it
- `I2C_CONFIG` refuses a clock no TWBR value can give, and accepts the default
  and 350 kHz, with TWBR rounded so the bus is never faster than asked
- `PWM_WRITE` starts its timer's clock, read **from the timer's registers**,
  because simavr does not run phase-correct 8-bit mode on the pin

Emulation, not simulation: simavr models the ADC, EEPROM, USART, SPI, TWI,
timers, GPIO with pin-change interrupts and the watchdog. `qemu-system-avr` was
rejected for this — it is limited to the USART and the 16-bit timer, and stubs
the rest.

Every harness carries a hard cycle-count bound, so a firmware that stops
answering fails the job instead of hanging it.

## Waits, not sleeps

A test waits for the thing it needs — a reply arrived, a byte was read — and
the wait has a bound. An expired bound fails the test, and the failure names
the wait and the bound. A fixed delay is too short on a loaded runner and too
long everywhere else, and when it is too short the failure blames the reply,
not the wait.

In the simavr harnesses the form is `run_until(done, budget)`, and
`wait_for(done, budget, what)` where an expired bound fails the row. Each
budget is a step count. `send()` puts each byte in once the device has read the one before it.
Two fixed paces stay in `boot_harness.c` because they are not waits:

- the junk stream's one byte per character time, because that rate is the
  input under test;
- the host bridge's slice of free running between host bytes. tfwctl, on the
  other end, bounds the exchange, and between bytes there is nothing to wait
  for.

`make lint-test-sleep`, part of `make lint`, fails on any `time.Sleep` in a
`*_test.go` and any `time.sleep(` in a `test_*.py` or `*_test.py`. It prints
`path:line: test-sleep` for each one.

`make lint-no-delay`, also part of `make lint`, holds the firmware to the same
rule: a `delay(`, `_delay_ms(`, `delayMicroseconds(` or `vTaskDelay(` call in
any `.c` or `.h` under `src/`, `boot/`, `boards/` or `include/` fails with `path:line: delay-call`.
A call split across lines (`delay`, then any blank or comment-only lines, then
`(10)`) is still a call, reported at the line of the name. Comment lines are skipped, and `_delay_us`, the bus-timing primitive behind
`tfw_hal_delay_us`, stays allowed.

`make lint-no-vtable`, also part of `make lint`, keeps the HAL substituted at
link time. In the same directories it refuses a function pointer that carries a
HAL function's name (`path:line: hal-pointer`) and a HAL function's address kept
in a table or a variable (`path:line: hal-address`). A callback parameter, and a
table of functions that are not the HAL's, stay allowed.

### Exemptions proposed, not granted

In these places the elapsed time is what is under test, so the fixed interval
is the stimulus, not a wait. They wait on #163 decision 4.

| Site | Interval | Why it is fixed |
|---|---|---|
| `test/integration/simavr/harness.c`, the tick check | 1 s of emulated clock | the millisecond tick ISR's count across exactly one second is the measurement |
| `test/integration/simavr/bench_harness.c`, the scheduler's firing sweep | 10 ms of emulated clock | the firmware's own tick must carry the millisecond counter past the deadline |
| `sdk/go/internal/peer/peer.go`, `ResetPulse` | 100 ms of DTR held off | the pulse length is what resets the board; there is no condition to watch |

## Tier 2, Cortex-M — the real images under QEMU

Two commands run the rows, each on `mps2-an505` and then `mps2-an500`:

```sh
make integration-test-cortex-m
make integration-test-cortex-m-wire
```

The first signs the application three ways with
`test/integration/cortex-m/cm_image.c` and runs
`test/integration/cortex-m/qemu_test.sh`, which boots each image in its own
`qemu-system-arm`, with the UART on a Unix socket, and checks it with
`wirecheck` (`test/integration/esp32/wirecheck`):

| Row | Image | What must hold |
|---|---|---|
| genuine | signed with the provisioned key | CAPS reports the board's id and tier 1, across a soft reset; QEMU is still up |
| tampered | one bit flipped after signing | tfw-boot refuses it: no PING is answered for the whole window, and QEMU is still up |
| otherkey | signed with another key | the same as tampered |
| unprovisioned | the genuine image, no platform block | tfw-boot refuses and says why: no PING is answered, an EVENT carries `TFW_ERR_NOT_PROVISIONED` (`wirecheck -refusal`), and QEMU is still up |
| hsm-* | the signed application built with `HSM=1` at `CRYPTO=soft`, which links the tamper-response engine; other images do not run these | a set under another key or below the floor is refused; the loop locks down on a lapsed heartbeat with no message sent |

The second boots the signed image with its UART on a pty and runs the tfwctl
wire suite (`make hw-test`) against it, resetting the guest with QMP
`system_reset` where a board's DTR line would
(`test/integration/cortex-m/qemu_wire_test.sh`), then the store, A/B, SPI,
PWM, I2C, tone, 1-Wire, pulse, reset-cause and fault rows, and on
`mps2-an500` the MPU rows. [`docs/cortex-m/engineering.md`](../cortex-m/engineering.md#the-suite-rows-per-board) lists every row per board.

No row sleeps: every wait is a bounded one (`CM_WAIT`, default 60 s, for an
answer; `CM_SILENT`, default 10 s, for a refused image's silence). A missing
`qemu-system-arm` fails the target with its Debian package's name, and a
missing Arm toolchain fails the build of the images; nothing skips.

## Tier 3 — build integrity

- **`size-check`** fails the build when an image exceeds its board budget. It is
  a prerequisite of `firmware`, not a report, so flash creep is caught on the
  commit that causes it. `make flash` makes the same check.
- **`reproducible-check`** builds twice, from clean copies of HEAD in
  different directories, and fails if the `.hex` differs. This is load-bearing: `FWHash` is signed evidence, so a
  verifier has to be able to recompute the measurement from source. Without
  that, a verdict is no better than trusting the hash the device reported.
- **`sdk-verify`** fails if `sdk/go` gains an in-house dependency: any module of
  the project's owner or organisation outside this repository. The projects
  above it in the stack import it, and a dependency pointing upward would make
  it unimportable by them. It also fails when `go list` does.
- **`lint`** is cppcheck with the board configuration supplied rather than its
  complaints suppressed — told the configuration it can analyse the code,
  whereas a suppression would also hide the next genuinely unknown macro.
- Grep gates, part of `lint`, print `path:line: rule` for each finding.
  `lint-timestamps` rejects `__DATE__` and `__TIME__` under `src/`, `boards/`,
  `include/` and `boot/`. `lint-conditionals` rejects a preprocessor
  conditional in any `.c` or `.h` under `src/`, `boot/`, `tools/` and
  `optee/`, except in the per-architecture HAL directories (`src/hal/*/`,
  `boot/hal/*/`), `commands.def`, the vendored `src/third_party` and a header's
  include guard. A default belongs in `include/tfw/config.h`, where a board can
  override it.

## Tier 4 — the cycle budget

`make bench-check` counts what the shipped image spends, on simavr's exact cycle
counter, and fails the build when any of it gets more expensive. It is
`size-check` for time.

The budgets are one table, `tfw_bench_budget` in `test/bench/targets.h`, one
row per metric, each carrying the project plan's target and its reasoning. A
row the firmware meets is enforced at its target. A row it does not meet is
enforced at what it costs now, prints `MISS` on every run, and cannot get
worse.

**[docs/development/performance.md](performance.md)** has the numbers, what
dominates each miss, how the tick ISR's span is defined, and a simavr modelling
defect that makes the emulated UART run at half rate unless the harness corrects
for it — which matters to tier 2 as well.

## The suite on a real board — `make hw-test` (not a gate)

```sh
make flash   BOARD=atmega2560 AVRDUDE_PORT=<port>
make hw-test BOARD=atmega2560 PORT=<port>
```

`make hw-test` runs the cross-implementation scenarios, the `tfwctl`
`TestFirmware*` tests that `make sdk-test` runs against `tfwsim`, against the
image flashed on a real board. Which rows those are, and the board each needs,
is tabled under [Which rows run on a board](#which-rows-run-on-a-board). Each drives one `tfwctl` verb and keeps its
refusals. They are the same scenarios, not a copy.
The one difference is the transport, chosen in `sdk/go/internal/peer`:

- With `TFW_HW_PORT` unset, which is every CI run, the peer is `tfwsim`.
- With `TFW_HW_PORT` set (`hw-test` sets it from `PORT`, and `TFW_HW_BOARD`
  from `BOARD`), the peer is the board on that port. The seam first resets the
  board the way `HW_RESET` names (`TFW_HW_RESET`). Unset, it pulses DTR, as
  avrdude does: every AVR board. `cmd:<command>` runs a command that resets
  the board, and `qmp:<socket>` sends QMP `system_reset` to an emulated board;
  any other value is refused. The `stm32h573i-dk` and the `nucleo-h563zi` on a
  serial port default to a `cmd:` reset through their probe, and `hw-test` then
  needs `CM_PROBE_SERIAL`.
  `PORT` may also be a board's wire over TCP: `tcp:<host>:<port>` dials a board
  that serves it (the ESP32 port), and `tcp-listen:<port>` waits for a board
  that dials out (the `stm32h573i-dk`'s `ETH_MAC=1` image). TCP has no DTR, so
  such a board is found running, and the BOOT-event row is skipped, unless
  `HW_RESET=cmd:` resets it; its bound is then 30 s (`peer.TCPResetBound`).
  The seam then waits for the board
  to transmit, up to 5 s (`peer.StartBound`; 30 s on the `stm32h573i-dk` and
  the `nucleo-h563zi`), and
  hands the first bytes, the BOOT event, to the suite unconsumed. Each test therefore gets a freshly reset board, as it would get a
  fresh `tfwsim` process.

It does not rely on opening the port to reset the board. A port left with
`-hupcl`, for example by a probe run's `stty`, keeps DTR up across close and
open. The board would then not reset and would send no BOOT event.

`BOARD` selects the pin facts the scenarios expect (`peerBoards` in
`sdk/go/cmd/tfwctl/e2e_pins_test.go`), and `CAPS` must report that board. `tfwsim` is the
328P. A board that is not in that table fails the run. So do a missing `PORT`,
a port that does not exist, and a board that does not answer within the
bound. None of these is a skip. Flash the image first: the target tests what
is on the board and flashes nothing.

It is outside `make ci` because CI has no board. The seam itself is
unit-tested on the host (`sdk/go/internal/peer`), and that test is in
`make sdk-test`.

### Which rows run on a board

```sh
make hw-test BOARD=<board> PORT=<serial port> [HW_ETH=<ip:port>] \
  DEVICEID=<hex X||Y> CRI_DIGEST=<hex> OPERATOR_KEY=<operator key PEM>
```

That one command runs the rows below that the board's image serves. Each reaches its device through
`sdk/go/cmd/tfwctl/e2e_peer_test.go`, the serial rows' side of the seam. The
rows need different images, so no single board passes them all. Each row checks
the crypto tier its image needs before anything else, and a board flashed with
the other tier fails the row with the tier named. A row about one feature
fails the same way, naming the feature and the board, when the image lacks it:
a CAPS bit that is clear, or the OTA stager, OTA_INFO or an application, which
CAPS has no bit for (#7). It is never skipped, and never ends early as a pass.
The one bench-wiring exception is `TestFirmwareSPILoopback`, which runs only
with `HW_SPI_LOOPBACK=1`, a jumper from MOSI to MISO.
So which rows run is chosen by name. On a board with an entry in
`boardImages` (`atmega328p`, `atmega2560`, `esp32p4-poe`, `stm32h573i-dk`,
`nucleo-h563zi`, `frdm-mcxn947`) the
command runs the rows its default image serves, chosen from that entry and
each row's needs in `firmwareRowNeeds`
(`sdk/go/cmd/tfwctl/e2e_rows_test.go`). A row in no list fails the run, and so
does a board with no list. `HW_TEST_RUN`, when given, is the run instead, for
example `HW_TEST_RUN='^TestFirmwareOTA'`; `test/integration/cortex-m/qemu_wire_test.sh`
names the rows of each QEMU image that way. The refusal rows run where the
image lacks a family. Each asserts that the family's command is refused as
unknown, and that the soft tier answers OTA_ACTIVATE with no OTA_AUTH with
`AUTH_REQUIRED`.

A board that runs our firmware as TF-M's non-secure image serves only the CAPS
rows and the identity rows. `HW_TFM=1` selects those by name
(`HW_TFM_ROWS` in `mk/go.mk`), the same rows QEMU runs against that image
(`test/integration/cortex-m/qemu_tfm_wire_test.sh`), and the two that check a
digest only with `CRI_DIGEST`. It selects no `TestEthernet*` row, with `HW_ETH`
or without. `HW_TEST_RUN` replaces this selection too, and
[a TF-M board](hardware-enrollment.md#a-tf-m-board) has what the run needs.

| File | Rows (`TestFirmware*`) | The board they need | Values they take |
|---|---|---|---|
| `e2e_firmware_test.go` | every row | any tier, with the CAPS bit of the row's family; `AttestRefusedUnprovisioned` an image with no provisioned identity | `BOARD` |
| `e2e_dice_test.go` | the seven alias-certificate and evidence rows, and `AttestCertWithoutAnApplicationCarriesTheFirmwareMeasurement` | provisioned; the last with no application | `DEVICEID` |
| `e2e_dice_test.go` | `ElementReportsItsRootOfTrust` | element tier | — |
| `e2e_dice_test.go` | `BlankElementRefusesToAttest` | element tier, not yet provisioned | — |
| `e2e_dice_test.go` | `SoftwareTierStillCannotIssueACertificate` | soft tier; not yet provisioned, where the image has the ALIAS_CERT CAPS bit | — |
| `e2e_hsm_test.go` | `AliasCarriesTheRecordDigest` | provisioned, with the ALIAS_CERT CAPS bit and the security-event record: `mps2-an505` on QEMU | — |
| `e2e_auth_test.go` | the five AUTH rows | the AUTH_SESSION CAPS bit, provisioned with an operator key | `OPERATOR_KEY` |
| `e2e_attestcsr_test.go` | the four signature and caps rows, and `AttestCSRRefusesBWithNoCertificateMintedForIt` | provisioned, with the ATTEST_CSR CAPS bit | `DEVICEID`, `CRI_DIGEST` |
| `e2e_attestcsr_test.go` | `ElementWithoutTheCapsBitIsRefusedAsUnsupported` | any board | — |
| `e2e_attestcsr_test.go` | `AttestCSRReportsADeviceThatCannotIssueOne` | soft tier; not yet provisioned, where the image has the ATTEST_CSR CAPS bit | — |
| `e2e_ota_test.go` | `OTAAuthLetsTheCommandPastTheGate` | soft tier with the OTA stager | — |
| `e2e_ota_test.go` | `OTAInfo`, `OTAActivate`, `OTAConfirm` | the OTA stager; `OTAInfo` the element tier, the other two the AUTH_SESSION CAPS bit; `OTAInfo` and `OTAConfirm` also OTA_INFO and OTA_CONFIRM (`BOOT_AB=1`); provisioned with an operator key, OTA state fresh | `OPERATOR_KEY` |
| `e2e_app_test.go` | `AppReportsItsApplication` | soft tier, the heartbeat application image | — |
| `e2e_app_test.go` | `AppIsAnUnknownCommandWithoutAnApplication` | soft tier, no application | — |
| `e2e_refusal_test.go` | `RefusesTheAuthSessionItsCapsLacks`, `RefusesAttestCSRItsCapsLacks` | CAPS bit 14, or bit 15, clear | — |
| `e2e_refusal_test.go` | `SoftTierOTAActivateWithoutOTAAuthIsAuthRequired` | soft tier with the OTA stager, nothing staged | — |
| `e2e_refusal_board_test.go` (`hwtest` tag, hw-test only) | `Refuses{Analog,PWM,Pulse,EEPROM,I2C,SPI,OneWire}ItsCapsLacks` | that family's CAPS bit clear | — |

On a board, a row checks the identity the board reports over `PORT`: its serial
number and FWHash. It checks the DeviceID key against `DEVICEID` and the CSR
digest against `CRI_DIGEST`, both described in the next section. The operator
key is `OPERATOR_KEY`, the PEM file of the key `tfwprov` provisioned the board
to trust, in the form `tfwctl auth` reads. `hw-test` passes it as
`TFW_HW_OPERATOR_KEY`. A row that needs one of these values fails when it is
unset and names the value.

The OTA rows hand over any 64 bytes as the signature. The application only
holds that signature; tfw-boot verifies it at reset. So the image
`ota-activate` leaves PENDING on a board is refused at the board's next reset.

Every `TestE2E*` row stays on `tfwsim`: `hw-test` runs only `TestFirmware*`
and `TestEthernet*` rows. Among them:

| Row | Why it is simulator-only |
|---|---|
| `TestE2EAttestCertSameNonceIsReproducible` | the element model signs with a deterministic k; the part draws its own |
| `TestE2EAttestRejectsAWrongLengthNonceBeforeTheWire` | it reaches no device |
| `TestE2EAttestCertCarriesTheApplicationsEvidence` | it holds the evidence frame's FWHash to the known `TestFWHash`; a board's FWHash is read from claim 273, which on this image carries the application's bytes |
| `TestE2ETheDefaultElementHasNoOperatorToAuthenticate` | it pins the simulator's default, a zero operator key; a board's is whatever `tfwprov` wrote |
| `TestE2ENetcfgSetPointsTheDeviceAtTheWrittenEndpoint` | it needs an erased network block, an image only the simulator is handed, and on a board `netcfg set` would overwrite the provisioned block |
| `TestE2ESimprocStartRunsTheSimulatorAndCloseEndsIt` | it tests the simulator process itself |
| every row of `e2e_auto_test.go` | they vary whether the element answers, a simulator option; a board is wired one way |
| every row of `e2e_launch_test.go` | they test the simulator's launch options, and a board has none |

### The Ethernet rows on a board

```sh
make hw-test BOARD=<board> PORT=<serial port> HW_ETH=<ip:port> DEVICEID=<hex X||Y> CRI_DIGEST=<hex>
```

`HW_ETH` adds the `TestEthernet*` rows to the run: every row of
`sdk/go/cmd/tfwctl/e2e_ethernet_test.go` (CAPS, ATTEST, the alias certificate,
the CSR signature, the allow-list refusals, the OTA staging ids, AUTH_CHALLENGE
and OTA_INFO refused as unknown, OTA_ACTIVATE and OTA_CONFIRM admitted but
`AUTH_REQUIRED` without an operator session, serial and Ethernet side by side,
the network block read
back) and the three staging rows of `e2e_ota_test.go`: an image staged, a
length that is not whole pages refused, and a staging loop refused once its
budget is spent. `HW_ETH` is the `ip:port` on
the bench host that the board's network block names as its endpoint
(`tfwctl netcfg`); `hw-test` passes it as `TFW_HW_ETH`, and it has no default.
It is not `ETH`, the firmware build's Ethernet switch, which a board's
`profile.mk` may set: the 2560's says `ETH ?= 1`.

`HW_ETH_LISTEN` (`TFW_HW_ETH_LISTEN`) is the `ip:port` this host listens on
when it is not `HW_ETH`: behind a NAT or a published port, `0.0.0.0:7020` for
example. Unset, the suite listens on `HW_ETH`.

The rows take the same seam as the serial ones. Each listens where
`peer.Target.Listen` says: a loopback port the kernel picks for `tfwsim`,
written into the simulator's network block, or `HW_ETH_LISTEN`, else `HW_ETH`,
on a board. Each then
starts the device through `peer.Start`, which resets a board through `PORT`,
and waits for the device to dial, up to 30 s. There is no wall-clock wait. A
board that never dials fails the row, and so do `HW_ETH` without `PORT`, an `HW_ETH`
that is not an `ip:port`, and port 0.

The assertions are the same on both peers. Where a row checks the device's
identity, `tfwsim` is expected to answer as the documented test identity. A
board is expected to answer as itself:

- its crypto tier and serial number are the ones it reports over `PORT`;
- its DeviceID key is `DEVICEID`, the hex X||Y `tfwprov --commit` printed (the
  same value `hw-enroll` takes);
- the CSR row's digest is `CRI_DIGEST`, the SHA-256 of the
  CertificationRequestInfo the board signs for b = 00 01 … 1f. go-xkms builds
  that structure (go-xkms#1441), and `tfwctl` does not.

A row that needs `DEVICEID` or `CRI_DIGEST` fails when it is unset. The rows
expect an element-tier image: CAPS must report the attestation commands, and
the staging rows need the OTA stager linked.

## Enrolling a real board — `make hw-enroll` (not a gate)

```sh
make hw-enroll DEVICE=<port> DEVICEID=<hex X||Y from tfwprov>
```

This is issue #7's recorded run. It enrolls a flashed, provisioned
element-tier board through device-attest-01 and writes a run record to commit
under `docs/development/enrollment-runs/`. The harness is
`TestHardwareEnrollment` (`xkms/e2e`); `make hw-enroll` runs it on a board, and
`make xkms-test` leaves the `xkms/e2e` package out (#163 decision 2).
Without `DEVICE` it fails. The procedure, the preconditions and
their blockers are in
**[docs/development/hardware-enrollment.md](hardware-enrollment.md)**.

## Golden vectors

The protocol codec necessarily exists twice — in C for the device and in Go for
the host — because Go does not run on an ATmega328P. The shared hex vectors are
what hold the two to the same wire, and `make verify-vectors` asserts both
implementations produce them. They are two files, because neither language can
include the other's, and without the gate the two would drift.

They are literals **on purpose**. A failure there is a wire break, not a test to
update.

## The development HSS/LMS signer

A hybrid board's manifest carries an HSS/LMS signature beside the ES256 one.
`scripts/dev_hsslms.py` makes it for builds and tests. It is for development
only: its seed is a literal in the script, so anyone can sign as this key, and
no image that trusts the key belongs in a product.

```sh
python3 scripts/dev_hsslms.py sign <message> <signature>   # the raw HSS signature
python3 scripts/dev_hsslms.py public-key [<out>]           # the 60-byte public key
```

The key is one tree of height 5 with `w` = 8, and the leaf follows from the
message, so leaves repeat. That would break a key whose seed is secret. The
script takes no key and no seed, so it cannot sign with a release key.

`make bench-sign` signs each file that is there and refuses when none is: the
manifest's `.suit-tbs` and the trailer's `.tbs` with the bench key (ES256), to
`.suit-sig` and `.sig`, and `.suit-tbs-pq`, which only a hybrid board has, with
this script, to `.suit-sig-pq`. `scripts/test_dev_hsslms.py`
checks the signer against the device's own verifier, `src/crypto/hsslms.c`,
built for the host.

## Running one thing

```sh
make host-test                 # all unit suites
./build/host/test_frame         # one suite
make integration-test-simavr    # simavr, needs the firmware built
make test                       # stage 2: unit, boot, board sweep, coverage, sanitizers
make security                   # stage 4: cppcheck, gosec, govulncheck, golangci-lint, secrets
make deps-check                 # stage 5: pins and Go requires against their latest release
make bench-check                # the cycle budget, both benchmarked boards
make bench-run BOARD=atmega2560 # one board
make coverage                   # with the 90 % floor enforced
make ci                         # stages 1 to 4, xkms suites included
make platform-bake-build-check  # in `make ci`: the bench bake image links for both boards, under its flash ceiling
make xkms-test xkms-coverage    # every xkms package but xkms/e2e; the unit tests' 90 % floor, no simulator
make xkms-security xkms-deps-check  # its security and latest-version checks
make hw-test BOARD=atmega2560 PORT=<port>  # the cross-implementation suite on a flashed board
make hw-test BOARD=atmega2560 PORT=<port> HW_ETH=<ip:port> DEVICEID=<hex> CRI_DIGEST=<hex> OPERATOR_KEY=<pem>  # every row a board runs, the Ethernet rows too
make hw-enroll DEVICE=<port> DEVICEID=<hex>  # issue #7's enrollment run on a provisioned board
```

The xkms adapter module needs the private go-xkms module. `xkms-test` and
`xkms-coverage` are gates of `make ci`, and `xkms-security` is part of
`make security`; `xkms-deps-check` is part of `make deps-check`, which `make ci`
does not run. See `building.md`.

Tier 2 needs the AVR toolchain and `libsimavr`; `make docker-ci` runs the
whole gate in the devcontainer if you do not have them locally.

## What this deliberately does not do

- **No hardware in CI.** No USB, no serial port, no flashing. A gate that needs
  a device plugged in is a gate that fails for reasons unrelated to the change.
  `make hw-test` is run by hand, on a bench.
- **No mocking of the firmware itself.** `tfwsim` is the real firmware sources
  compiled for x86; the simavr harness is the real image. Neither is a stub, so
  neither can drift from what ships.
- **No timing assertions tighter than the emulator is honest about.** The tick
  rate is checked as ~1 kHz within a tolerance, not to the cycle.

## The test standard

- Integration tests are the CLI-driven E2E suites, `tfwctl` driving the
  device on every transport (`sdk/go/cmd/tfwctl/e2e_*_test.go`). A lower
  layer is tested by its package's unit suite, in memory, with fakes. A test
  that starts a simulator carries the `tfwsim` build tag, which `make sdk-test`,
  `make xkms-test` and `make hw-test` compile in.
- Every Go package is unit-tested to 90 % or better. `make sdk-coverage` and
  `make xkms-coverage` fail when any one package is under the floor, not only
  the module total (`go-cover-floor`, `mk/go.mk`), and build no simulator.
  `make coverage` holds the C sources to 90 % (`mk/host.mk`).
- No test sleeps (`make lint-test-sleep`). Production code sleeps only where
  the delay is the protocol: `internal/peer`'s board reset and
  `scripts/deps-check.py`'s backoff. The firmware has no blocking delay
  (`make lint-no-delay`).
