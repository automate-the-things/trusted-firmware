# Building and testing

> **Status: NORMATIVE** · Scope: the build system · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

Nothing here requires an AVR toolchain on your machine. `make docker-build`
produces the devcontainer with all of it, and every other target runs inside it.

## Layout

```
Makefile, mk/    the build: CI runs the same targets a developer runs; mk/arch/ per architecture
include/tfw/     the contracts: status, protocol, config, HAL, board
src/proto/       CRC, framing, transport, the UART and Ethernet links
src/core/        bounded cursors, command dispatch
src/caps/        capability modules, one per command group
src/crypto/      the firmware's cryptography
src/net/         the WIZnet drivers, network configuration, DHCP
src/store/       persistent storage
src/tz/          the TrustZone secure side
src/hal/<arch>/  the firmware's HAL, the only firmware code that touches a register (avr, cortex-m, esp32; per-SoC directories under cortex-m)
src/third_party/ vendored cryptography (micro-ecc, ed25519-donna)
boot/            tfw-boot, the bootloader; its own HAL in boot/hal/<arch>/
boards/          per-board descriptors: data, not code
sdk/go/          the host SDK, tfwctl and tfwprov
xkms/            the go-xkms device adapter (its own Go module)
optee/           the OP-TEE trusted application and vault
tools/           tfwsim (the firmware, built for the host), image-seal, suit-emit, platform-bake
test/            unit, integration, model, bench and hardware tests
testdata/        the wire vectors, shared with sdk/go
third_party/     vendored sources (lwIP)
docs/            the specification and every feature's documents
scripts/         the checks CI runs
docker/, build/  the toolchain images
```

## The image

`build/docker/devcontainer/Dockerfile` is the one image the gate runs in
(handbook devcontainer.md §1). Its stages:

| Stage | Contents | Runs |
|---|---|---|
| `tools`, `modules` | build-only: the Go-built analysis tools at their pins; the module cache for `sdk/go`, `test/integration/esp32` and `xkms/`, fetched with the forge credentials as a BuildKit secret | nothing; copied into the stages below |
| `go-install`, `esp32-modules` | build-only: Go by checksum, for `base` and `esp32`; the module cache for `sdk/go` and `test/integration/esp32` alone, fetched without credentials | nothing; copied into the stages below |
| `base` | Debian trixie-slim by digest, the AVR, Arm Cortex-M and host toolchains and `qemu-system-arm` (`docker/packages.txt`), Go by checksum, a non-root user, the module cache with `GOPROXY=off` | nothing on its own |
| `toolchain` | `base` + the `[toolchain]` packages (cppcheck, gcovr, lcov, clang-format/-tidy, PyYAML), golangci-lint, actionlint, gosec, govulncheck, trivy, gh, shellcheck, cmake, git, jq | build, test, security, deps-check; `integration-test-cortex-m` |
| `integration` | `base` + the source baked in, no setuid bits, non-root | integration-test; `compose.yaml` beside it runs it read-only, without network or capabilities |
| `esp32-build` | build-only: Espressif's `espressif/idf:v5.5.5` by digest, with the pinned chips' tools and QEMU | nothing; its ESP-IDF tree is copied into `esp32` |
| `esp32` | Ubuntu by digest, the ESP-IDF tree from `esp32-build`, its QEMU, Go and the module cache of `esp32-modules`: no private module, as CI hands this image on as an artifact | `esp32-build`, `esp32-qemu-test` |
| `optee` | `base` + the host packages the pinned OP-TEE build needs | the OP-TEE targets (`mk/optee.mk`) |

Every version is in `scripts/tool-pins.sh`. The Dockerfile sources it, and
`make deps-check` reads it. `docker/packages.txt` is the apt list: lines tagged
`[toolchain]` go to the toolchain stage only.

```sh
make docker-build MODULE_ENV_FILE=~/.config/gomodauth.env   # every stage
make docker-run CMD='make security' # one command in the toolchain image, tree mounted
make docker-ci                      # make ci in the toolchain image
make integration-test               # stage 3 in the integration image, under compose
```

`MODULE_ENV_FILE` holds the forge credentials (`GOPRIVATE` and the git
`GIT_CONFIG_*` lines) that reach the private go-xkms. They go in as a BuildKit
secret, never a build argument or a layer; without them `xkms/`'s modules do
not resolve and the build fails. The `esp32` image needs none.

`OPTEE_JOBS` is the number of parallel jobs of the OP-TEE build, for `make` and
for Buildroot. By default it is the CPU count, or one job for every 2 GiB of
memory when that is fewer, and at least 1; the memory is the container's limit
when it has one, else what the machine has available. Set it lower when the
compiler is killed for memory or the machine is shared:
`make <OP-TEE target> OPTEE_JOBS=4`.

On github.com a CI run builds the `esp32` image at most once. Its tag is the
hash of its inputs (`make -s esp32-hash`). `toolchain-image.yml` publishes it
from `main`, and Preflight looks for that build. When there is none, the
`esp32-image` job builds the image and hands it to the run's ESP32 jobs as an
artifact. A job takes the image by its id and gives that id to its later steps
as `ESP32_IMAGE`; a tag can be moved by another run on the same machine. Those
jobs run with `IMAGE_BUILD=never`:

| `IMAGE_BUILD` | `make docker-image-<family>` when no copy of the image is found |
|---|---|
| unset | builds it |
| `never` | fails, naming the image and the job that builds it |

Jobs that share a machine take turns over one image, so it is loaded or pulled
once, and the turn comes before the download. The turn is a lock on the Docker
daemon, a created container named `<repository>-ci-turn-<hash of the image
name>`, so jobs with no directory in common take turns too. It is awaited for
at most `IMAGE_LOCK_WAIT` seconds (900), and a lock whose holder gave no sign
of life for `IMAGE_LOCK_STALE` seconds (300) is removed. The first job that
pulls the published build by its digest records that for the run. The later
jobs of a pull request's run on that daemon take the image without asking the
registry. Any job there can write such a record, so a main or merge queue job
takes an image already on the machine only when its id is the published digest,
and otherwise pulls by digest
([`scripts/ensure-image.sh`](../../scripts/ensure-image.sh),
[`scripts/ci-image-cache.sh`](../../scripts/ci-image-cache.sh)).

Two cases rest on the record alone, and are accepted risks: a pull request's
job, and a main or merge queue job when nothing is published for the inputs or
the registry does not answer. A job that guesses a later run's id can write
that run's record first, and those jobs on that machine then use the image it
names. Such a job already controls the Docker daemon they share. A machine
that must exclude this gives its main and merge queue jobs a daemon of their
own.

On a self-hosted runner each run names the toolchain, integration and OP-TEE
images by a tag of its own, `<image>-r<run id>-<attempt>`, and builds each once
per machine; the run's other jobs there wait for that build
([`scripts/ci-image-once.sh`](../../scripts/ci-image-once.sh)). The tag without
that ending is a cache that any run may move. `scripts/reap-stale-ci-stacks.sh`
removes a run's tags once they are `REAP_IMAGE_MIN_AGE` seconds old and no
container of the run is left. `CI_IMAGE_RUN_TAG=1` turns this on; the workflows
set it, a hosted runner ignores it, and a build by hand uses the plain name.

`IMAGE_CLASS` is the trust class of the toolchain, `esp32` and `optee` images,
empty by default. When set, it ends the image's tag (`<hash>-<class>`) and names
the cache tag of a registry (`cache-<class>`), so a build of one class never
replaces an image of another. `ci.yml` sets `main` for a push and `pr` for
every other event. Leave it empty for a build by hand; set it to name an image
that CI built.

## The gate

The five stages of handbook ci-standard.md §1, each a target in `mk/stages.mk`,
wired as the fleet template wires them:

| Stage | Gates |
|---|---|
| `make build` | `firmware-matrix` (size budgets), `bootloader-check`, `sdk-build`, `tfwsim`, `tfwsim-atecc608a`, `tfwsim-app-example`, `reproducible-check` (and again for the example application on the ATmega2560), `bootloader-reproducible-check`, `provenance`, `sbom`, `app-firmware-check` (ATmega2560 and `mps2-an505`), `platform-bake-no-link-check`, `platform-bake-build-check`, `header-deps-check` |
| `make test` | `TEST_GATES`: `host-test`, `boot-test`, `board-sweep`, `coverage`, `test-asan-host-1`, `test-asan-host-2`, `test-asan-boot`, `verify-vectors`, `xkms-coverage`, `sdk-coverage`, `scripts-test` |
| `make integration-test` | `integration-test-host` in the integration image: `integration-test-simavr`, `integration-test-boot`, `sdk-test` (with the cross-implementation suite), `app-sdk-check`, `xkms-test`, `xkms-test-v1`, `xkms-e2e-soft` |
| `make security` | `security-novuln`: `lint` (cppcheck, the `#if`, `__DATE__`, test-sleep and delay-call greps, arch-leak, actionlint), `lint-arch-leak-selftest`, `lint-grep-selftest`, `go-tags-selftest`, `esp32-overlay-selftest`, `verify-vendor`, `releasability`, `releasability-test`, `sdk-lint`, `sdk-verify`, `go-vet`, `go-mod-verify`, `go-gosec`, `go-golangci` (`.golangci.yml`), `xkms-security`, `secrets-scan`; then `vuln`: `go-govulncheck`, `xkms-vuln` |
| `make deps-check` | `scripts/deps-check.py`: every pin in `scripts/tool-pins.sh` and every Go require, `xkms/` included, against its latest release |

`make security` is `security-novuln`, the gates that read only the tree and
what the CI Gate's Security job runs, then `vuln`, which reads the
vulnerability database and so runs in `scans.yml` on main, never in the CI Gate; `make security` and `make ci` run both.

CI runs `make test` in the `unit` job, a matrix of seven legs: one per
`make test-shard-<n>` and the sdk/go race suite. The six shards are
`TEST_SHARD_1` to `TEST_SHARD_6` in `mk/stages.mk`, balanced by duration:

| Shard | Gates |
|---|---|
| 1 | `host-test`, `board-sweep`, `xkms-coverage` |
| 2 | `coverage`, `verify-vectors` |
| 3 | `test-asan-host-1`, `sdk-coverage` |
| 4 | `test-asan-host-2` |
| 5 | `test-asan-boot` |
| 6 | `boot-test`, `scripts-test` |

`test-asan-host-1` and `-2` each run half of the host suites under the
sanitizers; `test-asan` runs all of it in one make. A shard runs every gate in
it even after one fails, prints one `PASS` or `FAIL` line per gate with its
seconds, and fails if any gate did. `scripts/test_unit_shards.py` holds each
gate to exactly one shard, and any red leg fails the CI Gate.

CI's `integration` job is a matrix of five legs, `make integration-test-shard-<n>`
(`IT_SHARD_1` to `IT_SHARD_5` in `mk/stages.mk`): together they are
`IT_GATES`, with `integration-test-boot` split into its parts.
`scripts/test_it_shards.py` holds that.

The two Go coverage floors in `make test` measure unit tests alone. No
simulator is built or started for them. `sdk-coverage` compiles `sdk/go`
without the `tfwsim` tag. `xkms-coverage` tests every `xkms/` package except
`xkms/e2e`, and prints each package's figure and the total against its 90 %
floor. Its device-attest-01 checks run in `xkms/avr` against simulator frames
recorded once as literals (`xkms/avr/device_attest_vectors_test.go`, with the
command that recorded them). The simulator suites run in `make integration-test`:
`sdk-test` runs the cross-implementation suite. `xkms-test` runs every
`xkms/` package's tests except `xkms/e2e`'s, then `xkms-vet`, which vets the
frame recorder that no test compiles, and the module without the `tfwsim` tag the
tests build with. `xkms-test-v1` and `xkms-e2e-soft` run named
`xkms/e2e` tests against the simulators. `TestHardwareEnrollment`, the board
run, is `make hw-enroll`'s alone.

Each stage first checks for its tools and fails if one is missing. Run it in
the image instead. A pin may sit behind its latest release only with its reason
written in place: `HELD_<NAME>` in the pin file, or a `held:` comment on the
require's line in go.mod. deps-check needs the network.

```sh
make ci          # build, test, integration-test-host, security: what CI requires, in place
make docker-ci   # the same, inside the toolchain image
make deps-check  # the fifth stage; needs the network, so not in `make ci`
```

`make ci` runs the third stage as `integration-test-host`, in place, so it needs
no docker daemon; CI's `integration` job runs `make integration-test` in the
image. `xkms/` is in the stages, so `make ci` needs go-xkms: in the image it is
in the module cache, elsewhere it needs the forge credentials.

CI (`.github/workflows/ci.yml`, the fleet template) runs `image` (build in
the devcontainer), `unit` (the test shards above and the race suite), `lint`
(`make security-novuln`, less the gates its step skips with `-o`, among them `lint`, `go-gosec` and `secrets-scan`), `lint-gates`, `cortex-m`, `tfm-secure`, `esp32-build`
and `esp32-qemu-test`, the OP-TEE, signature and soak jobs, and `integration` under compose, which a pull request runs only with the
`ci:full` label, and only when the change touches an integration path.
`make deps-check`, `make go-mod-verify`, `make vuln` and `trivy image` read
upstream, so they run in `.github/workflows/scans.yml`, never in the CI Gate.
`CI Gate` is the one required check.

The `tfm-secure` job runs `make tfm-secure BOARD=stm32h573i-dk`. After TF-M's
own build, that target and `make tfm-secure-dev` build the board's non-secure
images, the rows `TFM_NS_ROWS` names in its `profile.mk`. First
`scripts/tfm-ns-needs.py` checks in TF-M's source that the Non-secure side has
what `TFM_NS_NEEDS` names; one need that is not granted stops the target before
any row. Each row is then built, held to its size budget and signed by
`make tfm-ns-image` in `TFM_WORK/tfw-ns-<row>`, never in `TFM_NS_OUT`, which
holds the image the bench flashes. A board that names no row builds none.

`make help` lists every target.

The scaffold's common names run the targets above and below:

| Name | Runs |
|---|---|
| `make all` | `build` |
| `make fmt` | `gofmt -w` over `sdk/go`, `test/integration/esp32` and `xkms/`; the C sources are left alone |
| `make vet` | `go-vet`: gofmt and `go vet` on `test/integration/esp32`; `sdk-lint` does the same for `sdk/go` |
| `make gosec` | `go-gosec`: `sdk/go` and `test/integration/esp32`; `xkms-security` scans `xkms/` |
| `make bench` | `bench-run`: one board's image measured under simavr against its budget ([performance.md](performance.md)) |
| `make coverage-report` | `coverage`, `sdk-coverage` and `xkms-coverage`, one after another, each with its own floor |

## Host tests

```sh
make host-test   # the unit suite
make test-asan   # the same suite under AddressSanitizer and UBSan
make coverage    # with a 90% floor on the host-testable layers
```

The coverage filter deliberately excludes `src/hal/avr/`. Register pokes cannot
execute on x86, and counting code that cannot run would make the number mean
nothing.

`make test-asan` is a separate gate rather than a flag on the first.

`UECC_WORD` is the word size, in bytes, of micro-ecc in the host tests that link
it. The default is 1, the AVR's, so the tests run the code path an AVR
`tfw-boot` ships. Set `UECC_WORD=4` to run the path of the Cortex-M builds, or
`UECC_WORD=` for the word micro-ecc picks for the host, which is faster. Run
`make clean` first: a changed value does not rebuild the objects. It changes no
firmware image.

## Firmware

```sh
make firmware BOARD=atmega328p   # builds and enforces the size budget
make firmware-matrix             # every board, at every tier its profile claims
make reproducible-check          # two builds in different dirs must be identical
make flash AVRDUDE_PORT=<port>
```

Flashing over an ISP programmer, with the boot-flash EESAVE guard, is in
[`isp-route.md`](isp-route.md).

Boards: every directory under `boards/`; each one's id is in
[`board-id-registry.md`](../boards/board-id-registry.md#allocated-ids)
"Allocated ids". Of the four AVR boards, the ATmega328P builds only at
`CRYPTO=atecc608a` and refuses `CRYPTO=soft` (`BOARD_REFUSED_TIERS`); the ATmega2560 builds at `soft`, `atecc608a` and `auto`, its
default; the ATmega32u4 at `soft`, its default, and `atecc608a`; and the
ATtiny85 only at `CRYPTO=none`, because neither of
the others is possible on a part with no I2C and no boot section. `BOARD_TIERS`
in a board's `profile.mk`, or the `soft atecc608a` default in `mk/firmware.mk`,
is where that is recorded, and `firmware-matrix` reads it
rather than assuming a cross product.

The build takes the architecture from the board: every `boards/<board>/profile.mk`
names its `ARCH` (`avr`, `cortex-m` or `esp32`), and `mk/firmware.mk` and `mk/boot.mk` — which name no
toolchain, flag or HAL path — pick up `mk/arch/$(ARCH).mk` (toolchain, flags,
size, programmer, linker placement) and `src/hal/$(ARCH)/`. A second architecture
is a directory, not an edit to those files. `BOARD=` is unchanged.

`make provenance` records `arch`, `compiler` and `toolchain` for each image, using
whatever the architecture file names — nothing in `mk/release.mk` says `avr`.

`make sbom` writes one CycloneDX SBOM for each board and tier,
`build/release/<board>-<tier>.cdx.json`, and `cyclonedx validate` checks it. It
lists the vendored trees that the `.d` files of the image's objects name, each at
the version and commit of its pin file, with the local patches it carries and the
SHA-256 of the pin file, which holds the digests of the vendored files; then the
compiler and the installed package of the C library that compiler links. A source
under a `third_party` directory that `scripts/sbom-components.json` does not name
fails the target; third-party code anywhere else is not detected.
`make sbom-one BOARD=<board> CRYPTO=<tier>` writes one file.

`make licence-check` holds the licence of every dependency to
[`docs/licence-allowlist`](../licence-allowlist), offline, in the toolchain
image. It reads the SBOMs that `make sbom-go` writes with the dependencies of the
tests, and one of every entry of `scripts/sbom-components.json`. That file gives
each licence that no tool detects, with the file it was read from; a dependency
whose licence nobody has read is `unknown`, which no line of the list covers.
There is one line for each failure, and `make` prints `Error 1` for a dependency
off the list, `Error 2` for a malformed list or a missing input. No stage runs it.

## The simulator

```sh
make tfwsim
./build/host/tfwsim --pty        # prints a pty path on stderr
```

`tfwsim` is the firmware, not a model of it. The Go SDK's cross-implementation
tests run against it, which is what proves the C and Go codecs agree without
hardware.

```sh
make tfwsim-atecc608a            # or: make tfwsim CRYPTO=atecc608a
./build/host/tfwsim-atecc608a --pty --provision-element
```

The element-tier build links the real ATECC608A driver and provider against
`test/model/atecc608a.c`, so ATTEST and ATTEST_CERT produce DICE evidence over
the wire. It starts blank; its identity options and their limits (the model does
real P-256 under a published TEST key, so its evidence verifies and must never be
trusted) are in `docs/host-sdk/cli.md`.

## Cortex-M (QEMU `mps2-an505`)

```sh
make firmware BOARD=mps2-an505 CRYPTO=soft
make bootloader BOARD=mps2-an505 BOOT_TIER=soft BOOT_MEASURE=soft BOOT_SIG=p256-soft BOOT_OTA=0 BOOT_STORE=0
make integration-test-cortex-m   # builds both if needed, then boots them in QEMU
```

The QEMU boards are emulators, so there is nothing to flash.
`integration-test-cortex-m` (`mk/arch/cortex-m-targets.mk`) runs on each of
`CM_QEMU_BOARDS`, `mps2-an505` (Cortex-M33) and `mps2-an500` (Cortex-M7). It
builds the firmware and tfw-boot for the board and copies both images to raw
files. `test/integration/cortex-m/cm_image.c` writes a fresh
P-256 public key and UDS into tfw-boot's slots, signs the application three
ways and writes the platform block.
`test/integration/cortex-m/qemu_test.sh` then boots each image in its own
`qemu-system-arm`, with the UART on a Unix socket:

- the genuine image must answer CAPS with the board's id (`0x40` for
  `mps2-an505`, `0x42` for `mps2-an500`) and tier 1, take a soft reset, and
  answer again;
- the tampered image and the image signed with another key must get no answer
  for a bounded window, and QEMU must still be running at the end of it;
- with no platform block tfw-boot refuses and names `TFW_ERR_NOT_PROVISIONED`.

`make integration-test-cortex-m-wire` runs the tfwctl wire suite on both
boards through a pty.

The Arm toolchain and QEMU are in `docker/packages.txt`, so the toolchain image
has them. The target is not in `make ci`. CI's `cortex-m` job runs it and
`integration-test-cortex-m-wire`.

## ESP32 (ESP-IDF)

```sh
make esp32-build BOARD=esp32-qemu ESP_TARGET=esp32c3   # or ESP_TARGET=esp32
make esp32-build BOARD=esp32p4-poe
make esp32-qemu-test   # both esp32-qemu machines in Espressif's QEMU
```

The board gets its IPv4 address from DHCP. For a network with no DHCP server, set
a static address in the board's `boards/<board>/sdkconfig.defaults` (the
`esp32p4-poe` file carries the lines commented out) or in a file of your own,
passed as `ESP_SDKCONFIG_EXTRA`. It takes a space-separated list of files,
applied in the order given after the board's defaults, so a static-address
file composes with another overlay such as `boards/esp32p4-poe/sdkconfig.hil0`:

```sh
cat > static.defaults <<'EOF'
CONFIG_TFW_ETH_STATIC_IP=y
CONFIG_TFW_ETH_IP_ADDR="192.0.2.10"
CONFIG_TFW_ETH_NETMASK="255.255.255.0"
CONFIG_TFW_ETH_GATEWAY="192.0.2.1"
EOF
make esp32-build BOARD=esp32p4-poe ESP_SDKCONFIG_EXTRA=static.defaults
```

The addresses are RFC 5737 documentation addresses; use your network's.
`CONFIG_TFW_ETH_STATIC_IP` is off by default, and while it is off the DHCP client
runs and the three values are ignored. They are declared in
`mk/arch/esp32/main/Kconfig.projbuild`, and a value that is not a dotted quad
stops the build at configure time. With a static address no DHCP client runs.

Neither target is in `make ci`, and the toolchain image carries no ESP-IDF; CI's
`esp32-build` and `esp32-qemu-test` jobs run them in the devcontainer's `esp32`
stage, which has it. `esp32-qemu-test` runs nightly, on workflow_dispatch, on a push
to `main` and in the merge queue when the change touches an ESP32 path, never
on a pull request. Both refuse any toolchain but the pins in
[`adr-esp-idf-integration.md`](../multi-arch/adr-esp-idf-integration.md#toolchain-pins)
(`mk/arch/esp32.mk`). The install goes outside the clone, under `$HOME`. These
are the steps that worked on Debian 13 without root:

```sh
mkdir -p ~/esp && cd ~/esp
git clone --depth 1 -b v5.5.5 --recursive --shallow-submodules \
    https://github.com/espressif/esp-idf
cd esp-idf
./install.sh esp32,esp32c3,esp32p4
. ./export.sh
python tools/idf_tools.py install cmake ninja          # not installed on Linux by default
python tools/idf_tools.py install qemu-riscv32 qemu-xtensa
```

Three host gaps, each fixed without root:

- **No `ensurepip`** (Debian's `python3-venv` is absent): `install.sh` fails to
  create its Python environment. Create it at the path it names with the same
  interpreter, then rerun `install.sh`:
  `uv venv --seed --python /usr/bin/python3 ~/.espressif/python_env/idf5.5_py3.13_env`.
- **QEMU's shared libraries** (`libSDL2-2.0.so.0`, `libslirp.so.0`, and SDL's
  `libXss`, `libdecor-0`, `libsamplerate`): `idf_tools.py` removes a QEMU it
  cannot run. Download its archives with `idf_tools.py download qemu-riscv32
  qemu-xtensa`, unpack each into
  `~/.espressif/tools/qemu-<arch>/esp_develop_9.2.2_20260417/`, and unpack the
  Debian packages `libsdl2-2.0-0 libslirp0 libxss1 libdecor-0-0 libsamplerate0`
  (`apt-get download`, `dpkg-deb -x`) into a directory on `LD_LIBRARY_PATH`.
- **QEMU not on `PATH`**: add both
  `~/.espressif/tools/qemu-<arch>/esp_develop_9.2.2_20260417/qemu/bin`
  directories after `. ./export.sh`.

## Adding a board

A board is data, not code. Add `boards/<name>/` with:

- `board_profile.h` — pin count, sizing, feature deviations, port register addresses
- `board.c` — the pin table
- `profile.mk` — `ARCH`, MCU, clock, budgets, programmer, crypto tiers

Then add a test asserting the pin table against the datasheet, as
`test/unit/test_board_328p.c` does. **If adding a board requires touching
`src/`, that is a defect in the design rather than a property of the board** —
unless the part is missing a peripheral the HAL assumes, in which case the cost
is one new file under `src/hal/avr` shared with the next part that needs it.
[`docs/boards/adding-a-board.md`](../boards/adding-a-board.md) is the normative
version of all of this, and [`attiny85.md`](../boards/attiny85.md) is what
adding a part four times smaller than the next smallest actually cost.
