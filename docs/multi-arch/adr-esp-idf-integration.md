# ADR: the ESP-IDF integration boundary and transport

> **Status: NORMATIVE** · Scope: trusted-firmware (HAL, boot HAL, board profiles, build) · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

Decision status: ACCEPTED (decisions 1, 3, 5 and 8, and the composition in 2).
The P-256 DeviceID that replaces the DS DeviceID (decisions 2, 4, 6 and 7) and
layer 0's ES256 check are PROPOSED to the owner and implemented. Issue:
[#16](../../../../issues/16); implementation: [#48](../../../../issues/48).

The port runs on Espressif's QEMU and on the P4 board. This ADR records the
boundary that port is built on.

## The question

The firmware core is portable C behind a link-time HAL (`include/tfw/hal.h`) and
a boot HAL (`boot/boot_hal.h`). The ESP32-P4 brings an SDK that owns its boot
chain: ESP-IDF's ROM and second-stage bootloader, secure boot v2, flash
encryption, the partition table, OTA slots, eFuses, and the HMAC and DS
peripherals. The SPEC row `esp32-p4` says those are **composed, never
re-implemented** (L2). So where does ESP-IDF end and this repository begin? In
particular:

1. how the build meets ESP-IDF's CMake, and where the glue lives;
2. what is composed from ESP-IDF and what is ours;
3. where layer 0 (the measuring, CDI-deriving layer) runs relative to the
   second-stage bootloader;
4. where the DeviceID comes from, and how it squares with CDI derivation;
5. how the wire reaches the device over Ethernet;
6. the boot HAL's geometry, and NVM on partitions;
7. which emulator stands in for the board, and on what evidence;
8. which board ids it takes.

## Context

### What the core expects

- **One source list per image.** `mk/firmware.mk` decides from the board
  profile and the crypto tier which files make up an image (`FW_SRCS`). Features
  are whole files in or out, never `#if` outside the four permitted places.
- **A superloop.** `main()` never returns; it polls the transport, the
  scheduler and the system module.
- **A byte link.** `tfw_hal_uart_*` carries the framed wire protocol
  (`src/proto/frame.c`): SOF, length, sequence, CRC-16, resynchronisation on
  the next SOF.
- **A handoff.** Layer 0 leaves a 112-byte block (`include/tfw/boot.h`,
  version 4, #173) that `src/core/handoff.c` parses once and zeroes: tier,
  CDI, measurement, image version, reset cause, and on the soft tier the
  DeviceID seed.
- **The element-tier precedent.** On the ATECC608A the DeviceID key is
  hardware-resident and is *not* derived from the CDI; the CDI comes from the
  measurement and keys everything else (`docs/dice-attestation/architecture.md`).

### What the emulator offers

There is no `esp32p4` machine in Espressif's QEMU. The pinned build
(`esp_develop_9.2.2_20260417`) has `esp32`, `esp32c3` and `esp32s3`. Their QOM
trees (`info qom-tree` on the monitor) list these peripherals, which decide what
each can test:

| Machine | HMAC | DS | RSA | SHA | AES / XTS | eFuse (file-backed) | OpenCores Ethernet |
|---|---|---|---|---|---|---|---|
| `esp32c3` | `misc.esp32c3.hmac` | `misc.esp32c3.ds` | yes | yes | yes / yes | `nvram.esp32c3.efuse` | `open_eth` |
| `esp32` | — | — | yes | yes | yes / flash encryption | `nvram.esp32.efuse` | `open_eth` |

The ESP32-C3 is the only machine with the HMAC peripheral, which the identity
path needs (`deviceid_seed` in `src/hal/esp32/crypto_hmac_p256.c`). It is
RISC-V, like the P4, and its HMAC, DS and secure boot v2 are the same IP
generation as the P4's. The ESP32 (Xtensa) has neither HMAC nor DS, but it has
secure boot v2 (revision 3) and the same Ethernet model, so it proves the port
is not RISC-V-only and that the `none` tier boots under secure boot.

### Toolchain pins

Installed outside the clone by ESP-IDF's own `idf_tools.py`, never committed.
`mk/arch/esp32.mk` holds the ESP-IDF and QEMU pins. `make esp32-build` refuses
any other ESP-IDF, and `make esp32-qemu-test` any other QEMU
(`mk/arch/esp32-targets.mk`). GCC, CMake and Ninja are the versions ESP-IDF
`v5.5.5` pins; no target checks them:

| Tool | Pin |
|---|---|
| ESP-IDF | `v5.5.5` (`git clone -b v5.5.5 --recursive`, then `install.sh esp32,esp32c3,esp32p4`) |
| Espressif QEMU | `esp_develop_9.2.2_20260417` (`idf_tools.py install qemu-riscv32 qemu-xtensa`) |
| GCC | `riscv32-esp-elf` and `xtensa-esp-elf`, ESP-IDF `v5.5.5`'s pin |
| CMake / Ninja | ESP-IDF `v5.5.5`'s pins (`idf_tools.py install cmake ninja`) |

A measurement is only reproducible from source with the same toolchain, so the
pin is part of the trust story, not a convenience. `CONFIG_APP_REPRODUCIBLE_BUILD`
is on.

## Options

### 1. The build glue

- **(a) A component with its own source list.** The usual ESP-IDF layout. It
  is a second answer to "which files make up an image", free to drift from
  `mk/firmware.mk`, which every other architecture and the board sweep use.
- **(b) The core as a static library built by our Makefile, linked into an
  ESP-IDF project.** It needs ESP-IDF's exact compile flags, sysroot and
  per-target ABI options (`-mlongcalls` on Xtensa, among others) reproduced
  outside ESP-IDF. That is ESP-IDF's knowledge, re-implemented.
- **(c) An ESP-IDF project under `mk/arch/esp32/`, fed `FW_SRCS` by make.**
  `make esp32-build BOARD=<board>` evaluates `mk/firmware.mk` as for any board,
  then runs `idf.py` with the list (`-DTFW_SRCS`), the board directory and the
  feature defines. The project's one component registers exactly those
  sources. Layer 0 is a second, bootloader-side component under
  `boot/hal/esp32/bootloader_components/main`, added through ESP-IDF's
  `BOOTLOADER_EXTRA_COMPONENT_DIRS`.
- **(d) A thin consumer repository** (the escape hatch in `architecture.md`
  §1). Not needed: the ESP-IDF tree stays outside the clone, and the glue is a
  few small files.

### 2. Layer 0

- **(a) In the application.** An image that measures itself proves nothing.
- **(b) ESP-IDF's bootloader hooks** (`bootloader_before_init`,
  `bootloader_after_init`). They run before a slot is chosen, so they cannot
  measure the image about to boot.
- **(c) Replace the second-stage bootloader's entry, `call_start_cpu0`.**
  ESP-IDF supports this (`examples/custom_bootloader/bootloader_override`).
  Layer 0 calls ESP-IDF's own `bootloader_init`, partition-table load and slot
  selection, measures and hands off, then calls ESP-IDF's
  `bootloader_utility_load_boot_image`, which loads and jumps.

### 3. The DeviceID

- **(a) Derived from the UDS through the HMAC peripheral**, in P-256 form:
  the seed is `HMAC(UDS, label)` from the eFuse `HMAC_UP` key, and the
  DeviceID is the P-256 key derived from it. It matches the wire's 64-byte
  signature, the P-256 alias template and go-xkms's ES256 profile unchanged,
  and QEMU's `esp32c3` can test it.
- **(b) DS-held RSA, independent of the CDI.** The element-tier model, on the
  part's own key store. The DS ciphertext is computed from the private key at
  provisioning, under an eFuse HMAC key, so the key cannot be re-derived at
  boot. Rejected: the DICE DeviceID is ECDSA P-256 on every board, ES256 only;
  the wire's signatures are 64 bytes and its templates P-256, and an RSA
  DeviceID would need a paged signature (384–512 bytes) and an RSA profile in
  go-xkms. RSA stays only where a vendor's secure boot needs it: the ESP-IDF
  image signature, outside our DICE chain.
- **(c) The P4's ECDSA peripheral**, a P-256 key in an eFuse block that cannot
  be read out. It would keep the wire as it is, but QEMU models no ECDSA
  peripheral, so nothing here could test it. It stays the silicon-only
  hardening path.

### 4. The Ethernet transport

- **(a) UDP datagrams**, one frame each. Needs loss handling, reordering and
  retransmission the serial link never needed.
- **(b) TCP, the existing framing on the byte stream.** TCP supplies ordering
  and retransmission; the framing's CRC and resynchronisation still guard
  against a host bug. Nothing in `src/proto` or `sdk/go` changes.
- **(c) A new framing (length-prefixed, or TLS records).** A wire change for no
  gain at this layer; authentication is a separate decision (see Consequences).

### 5. The emulation target

- **(a) `esp32c3` only.** Covers identity, but leaves the Xtensa build unproved.
- **(b) `esp32c3` and `esp32`.** One board id, two machines (see below).
- **(c) Wait for an `esp32p4` QEMU machine.** None is announced.

## Decision

| # | Decision |
|---|---|
| 1 | **Glue (option 1c).** `mk/arch/esp32/` holds the ESP-IDF project (`CMakeLists.txt`, `main/CMakeLists.txt`, `sdkconfig.defaults`); `mk/arch/esp32-targets.mk` holds `esp32-build` and `esp32-qemu-test`. `FW_SRCS` is the only source list. `make firmware BOARD=<esp32 board>` refuses and names `esp32-build`. `make ci` is unchanged and runs none of this; two CI jobs, `esp32-build` and `esp32-qemu-test`, run the targets (see Consequences). |
| 2 | **Composed from ESP-IDF:** ROM and second-stage bootloader; secure boot v2 (RSA-3072, signing by `espsecure.py`, verification by `esp_image_verify`); flash encryption (release mode on the P4 board; off in QEMU); the partition table and OTA slot selection; the eFuse API; the HMAC peripheral (`esp_hmac_calculate`, ROM `ets_hmac_calculate_message` in layer 0); `esp_partition`; `esp_ota`; `esp_eth` and lwIP; the GPIO, LEDC, ADC one-shot, I2C master, SPI master and RMT drivers; `esp_timer`; FreeRTOS as the host of one task. **Ours:** layer 0 (`boot/hal/esp32/boot_l0.c`, its ES256 gate `boot/hal/esp32/l0_gate.c`), the boot HAL (`boot/hal/esp32/boot_hal_esp32.c`), the HAL (`src/hal/esp32/`), the `hmac-p256` crypto provider (`src/hal/esp32/crypto_hmac_p256.c`), the TCP byte link, and the QEMU harness. The DS peripheral is not used. |
| 3 | **Layer 0 replaces the second-stage bootloader's entry (option 2c).** The ROM verifies the bootloader (secure boot v2) and is the root. Layer 0 verifies the slot it is about to boot with `esp_image_verify`; the image's appended SHA-256, covered by the signature, is the **measurement**. Layer 0 then checks trailer v1 and the SUIT-subset manifest with ES256 (`l0_gate.c`), inside the span secure boot v2 signs, because every tfw-boot row verifies a signature (`docs/SPEC.md` row `ota`, item 23; [`../esp32-p4/architecture.md`](../esp32-p4/architecture.md) §2.2). The CDI is `HMAC-SHA256(UDS, measurement)`, computed by the HMAC peripheral from the eFuse key whose purpose is `HMAC_UP`, which is the UDS. The handoff goes into ESP-IDF's RTC-retained memory: its custom area (`CONFIG_BOOTLOADER_CUSTOM_RESERVE_RTC_SIZE=0x70`, the 112-byte version-4 handoff of #173), kept out of the record's CRC. A slot that fails verification hands off **no tier**, so a fallback slot boots without a CDI rather than with one derived for another image. ESP-IDF's loader then verifies again and loads: a second verification, about 40 ms in QEMU, kept rather than re-implementing the loader. |
| 4 | **DeviceID (option 3a).** The provider `hmac-p256` derives a P-256 DeviceID from the `HMAC_UP` UDS with `esp_hmac_calculate` (`deviceid_seed` in `src/hal/esp32/crypto_hmac_p256.c`, over `src/crypto/deviceid_p256.c`), never stored; the DS peripheral is out of the identity path ([`../esp32-p4/architecture.md`](../esp32-p4/architecture.md) §2.1). The DeviceID does not move with the measurement; the measurement reaches a verifier through the evidence the DeviceID signs. Option 3c stays the silicon-only hardening path. |
| 5 | **Transport (option 4b).** TCP, port **21574** (`0x5446`, "TF"; IANA lists 21555–21589 as unassigned), the existing framing unchanged on the stream, behind `tfw_hal_uart_*`. One host at a time, and a host in a session keeps it: a new connection is refused while the current host has moved a byte in the last `TFW_ESP_WIRE_IDLE_MS` (2000 ms), and replaces it only once it has gone quiet that long, because a connection the host has given up on, completed late by QEMU's port forward, would otherwise take the wire from a live OTA session. Every close is logged at WARN with its reason, and a refusal of a request is a status reply, never a closed socket. Bytes sent with no host connected are dropped, as on an unplugged UART. The address comes from DHCP, or from `CONFIG_TFW_ETH_STATIC_IP` and its address, mask and gateway (`mk/arch/esp32/main/Kconfig.projbuild`, applied in `src/hal/esp32/hal_eth.c`, off by default), never a literal in code. A host uses `sdk/go` on a `net.Conn` with `WithBootWait(0)`, since a connection does not reset the device. **The AVR Ethernet transport (#55, W5100/W5500) should take the same port and framing**, so that one host path serves both families. On AVR the port is configuration: the AVR Ethernet transport ([`docs/ethernet-transport/`](../ethernet-transport/)) leaves it to "the port the endpoint listens on", and 21574 is this ADR's proposal for that configured value. |
| 6 | **Geometry and NVM on partitions.** The boot HAL's flash page is the 4096-byte sector. The partition table sits at `0x10000`, because the RSA secure-boot bootloader with layer 0 (44–52 KiB) outgrows the default `0x8000`. Custom data subtypes: `tfw_plat` (`0x40`), the platform block, read-only to the application; `tfw_id` (`0x41`), reserved and not read; `tfw_eeprom` (`0x42`), the EEPROM capability, written by sector read-modify-write. Then ESP-IDF's `otadata`, and `ota_0` and `ota_1`, with the authorization and floor partitions between (`boards/esp32p4-poe/partitions.csv`). `tfw_plat` and `tfw_eeprom` are marked `encrypted`. |
| 7 | **Emulation target (option 5b).** `esp32c3` carries secure boot v2, the HMAC CDI, the P-256 DeviceID on `hmac-p256` and the wire (`boards/esp32-qemu/profile.mk`). `esp32` carries secure boot v2 and the wire on the `none` tier. Evidence: the QOM table above, and `make esp32-qemu-test` (see Consequences). |
| 8 | **Board ids, the fewest:** `0x80` `esp32p4-poe`, and `0x81` `esp32-qemu` for both machines (`BoardESP32P4PoE` and `BoardESP32QEMU` in `sdk/go/boardid.go`). CAPS already tells a host the one fact that differs between the machines, the crypto tier. A board is a build target, not a part, so the QEMU board is a board. |

## Consequences

- **What `make esp32-qemu-test` proves**, on each machine, with keys generated
  into the build directory at test time and never committed:
  - eFuses burned through QEMU's download mode with `espefuse.py`: the
    secure-boot key digest and enable bit; on the C3 also the UDS (`HMAC_UP`,
    KEY1, `test/integration/esp32/qemu_test.py`), and no DS key;
  - the ROM verifies the bootloader; the bootloader verifies the app with
    RSA-PSS; layer 0's measurement equals the image's own SHA-256;
  - the C3's CDI fingerprint equals `HMAC-SHA256(UDS, measurement)` computed
    on the host, and the DeviceID fingerprint equals `SHA-256(x ‖ y)` of the
    P-256 point the host derives from the UDS (pinned in
    `test/unit/test_deviceid_p256.c`), under which `ATTEST` verifies as ES256;
  - all three are identical across a soft reset and a cold start of a new QEMU
    on the same flash and eFuses; an EEPROM mark written over the wire
    survives both;
  - `sdk/go` answers PING, CAPS (board `0x81`, the expected tier) and SYS_INFO
    over the emulated Ethernet;
  - an app with one byte flipped and its checksum and SHA-256 fixed up, so
    that only the signature can notice, is refused: no measurement, no wire.
- **A gap in the ESP32 HMAC model.** ESP-IDF v5.5.5 offers no eFuse or
  register lock that stops a later stage from using the `HMAC_UP` key until
  the next reset. A signed application could
  compute the CDI of another measurement. Secure boot v2 limits this to signed
  code; it is a weaker property than a UDS that only layer 0 can reach, and is
  stated here rather than hidden.
- **Provisioning and entropy.** `tfw_crypto_random` is `esp_fill_random`.
  ESP-IDF documents its output as true random only while a noise source runs
  (the radio, or the SAR ADC through `bootloader_random_enable`), and the
  bootloader turns the SAR ADC source off before the app. The one key the part
  generates is the UDS: `PROVISION=1` on the `hmac-p256` tier links the wire
  handlers (`src/caps/provision.c`) over `src/caps/provision_uds.c` and
  `src/hal/esp32/prov_uds.c`. `PROV_GENKEY` draws the UDS with the SAR ADC
  noise source on for exactly the draw, burns it as a read- and
  write-protected `HMAC_UP` key, and returns the 64-byte DeviceID point; a
  second call is `PROTECTED_REGION` ([`../esp32-p4/architecture.md`](../esp32-p4/architecture.md)
  §2.4). Unit test `test_provision_uds`; QEMU step 12 of
  `test/integration/esp32/qemu_test.py`.
- **Flash encryption** is on in the P4 profile (release mode) and off in QEMU.
  Nothing in QEMU tests it.
- **OTA is on the wire through `esp_ota`, not through `RESET(1)`.** The
  session, `OTA_ACTIVATE`, `OTA_CONFIRM` and `OTA_INFO` run in the application
  ([`docs/ota/api.md`](../ota/api.md), "ESP32";
  [`../esp32-p4/architecture.md`](../esp32-p4/architecture.md) §2.3). `RESET(1)` is refused
  with `UNSUPPORTED`, as on a board with no boot section
  (`ARCH_UPDATE_REQUEST := arch`, `mk/arch/esp32.mk`), not silently turned into a soft reset: it
  asks for a bootloader session this bootloader never opens. `esp_ota` owns
  the slot writes, so the AVR page and counter widths never reach the P4's
  flash, and the wire's `OTA_BEGIN` size and `OTA_DATA` offset are u32, which
  addresses a 6 MB slot with no wire change.
- **Anti-rollback is on in QEMU only.** The esp32c3 QEMU machine runs ESP-IDF's
  anti-rollback on its file-backed eFuses; no board does. No release
  advances a board's eFuse floor, and no eFuse is burned, before the first v1
  production release candidate, after a fuse simulation tier.
- **Reset causes.** ESP-IDF reports a software reset and a panic; the port
  maps them to `TFW_RESET_SOFTWARE` (5) and `TFW_RESET_PANIC` (6)
  (`include/tfw/types.h`, `src/hal/esp32/hal_sys.c`,
  `boot/hal/esp32/boot_hal_esp32.c`), named in `sdk/go/device.go`.
- **Pulse capture.** The P4 board captures pulses with RMT
  (`src/hal/esp32/hal_pulse_rmt.c`, `ESP_PULSE := rmt` in its `profile.mk`);
  the QEMU board keeps `hal_pulse.c`'s poll of `esp_timer`.
- **The EEPROM capability wears a flash sector per write**, about 100 000
  cycles. Acceptable for configuration; not for counters.
- **The wire is unauthenticated on a network,** as it is on a serial cable,
  but a network reaches further. Until an authenticated transport exists, a
  deployment keeps the device on a management network.
- **The C6 co-processor** on the P4 board is held in reset from the first
  instruction of `tfw_hal_init` (`TFW_ESP_COPROC_EN_GPIO`, latched with
  `gpio_hold_en`), so no firmware runs on it and its radio never starts.
- **CI covers the port in its own jobs, not in `make ci`.** The `make ci` image
  (the `toolchain` stage of `build/docker/devcontainer/Dockerfile`) has no
  ESP-IDF, and a gate that cannot run would be a failure, not a skip. The
  Dockerfile's `esp32-build` stage starts from Espressif's
  `espressif/idf:v5.5.5` image pinned by digest and installs Espressif QEMU
  `esp_develop_9.2.2_20260417` (`qemu-riscv32`, `qemu-xtensa`), CMake and
  Ninja. Its `esp32` stage is Ubuntu 24.04 pinned by digest, with ESP-IDF and
  those tools copied from `esp32-build`, and Go. In that image the
  `esp32-build` job runs `make esp32-build BOARD=esp32p4-poe`, the only place
  the P4 image is built, since no emulator exists for it, and links the
  `esp32-qemu` images without running them. It runs on a push, nightly, and
  on a PR or a merge-queue run that changes an ESP32 path. A push that has a
  merge-queue proof, and a merge-queue run whose tree a green PR run tested,
  skip it. The
  `esp32-qemu-test` job is a matrix of legs, one machine and one part of
  `qemu_test.py` each (`make esp32-qemu-test-<machine> ESP_QEMU_PART=<part>`);
  together they run all of `make esp32-qemu-test` on `esp32c3` and on
  `esp32`. It runs in the merge queue when
  the change touches an ESP32 path, nightly, and on a push to main that has no
  merge-queue run; never on a PR. Neither job has a skip guard: a missing
  ESP-IDF or QEMU fails it. The `CI Gate` accepts a skipped `esp32-build` only
  on a PR or merge-queue run with no ESP32 path change or in the two proven
  cases above, and a skipped `esp32-qemu-test` only on a PR, on a merge-queue
  run with no ESP32 path change, or on a push that has a merge-queue proof.
  Otherwise either one skipped or failed fails the gate. A change to `.md`
  files and files under `docs/` only touches no ESP32 path, so both jobs skip
  on its PR and in the merge queue, and the gate accepts it.

## Open work

The silicon runs that burn eFuses (the UDS, the secure-boot key digest, flash
encryption, the eFuse floor, download mode and JTAG) each need the owner's
written decision first; they are the remaining slices of
[`esp32-p4/engineering.md`](../esp32-p4/engineering.md).
