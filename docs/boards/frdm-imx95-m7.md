# FRDM-IMX95-PRO, the i.MX 95's Cortex-M7

> **Status: REFERENCE** · Last verified: 2026-12-27
>
> SPEC rows `imx95`, `cortex-m`, `ota` and `hsm-self-defence`;
> `boards/frdm-imx95-m7/` and `src/hal/cortex-m/imx95/`, built. An earlier M7
> image was started on the board and its console stayed silent
> ([the bench record](../development/bench/frdm-imx95.md)); the present image has not run there. A profile of the board and of what this project builds for it. Its design,
> with every source and every open question, is
> [`../imx95/architecture.md`](../imx95/architecture.md) ("the
> design" below; its sections 3, 7, 9 and 10, the board as built among them,
> are in [`../imx95/engineering.md`](../imx95/engineering.md)); this page cites it or `boards/frdm-imx95-m7/` for each fact
> and adds none of its own. A fact neither gives is marked **to confirm against
> IMX95RM**, the i.MX 95 Reference Manual, which this project holds outside this repository.

## Who owns what

Who owns which part of the i.MX 95:

| Part | Owner | What runs there |
|---|---|---|
| Cortex-A55 secure world | upstream Arm Trusted Firmware-A and OP-TEE, from NXP's BSP | Not code of this project. go-trusted-platform and go-xkms run in Linux on the A55 and reach TrustZone through OP-TEE: the firmware TPM trusted application through the kernel's TPM resource-manager device, the PKCS#11 trusted application through go-xkms's PKCS#11 backend, and the kernel's TEE device for any custom trusted application |
| Cortex-M33 | NXP | The System Manager, NXP firmware |
| EdgeLock Enclave | NXP | The hardware root |
| Cortex-M7 | **this project** | trusted-firmware: the firmware core and the application, board id `0x41` |

trusted-firmware stays the Cortex-M product, and on the i.MX 95 that is the M7.
The design's section 1 already splits the M7's work three ways (ours,
trusted-imx95's and NXP's); the table above adds the A55 side. The `optee-trustzone`
row is not this board's: it designs a TrustZone-A secure world on QEMU `virt`,
and on the i.MX 95 that world is the BSP's.

## The board

| | | Source |
|---|---|---|
| Board id | `0x41`, recorded in [`board-id-registry.md`](board-id-registry.md) | `boards/frdm-imx95-m7/board_profile.h` (`TFW_BOARD_ID`); the design, question 20 |
| Board | NXP FRDM-IMX95-PRO | UM12527 Rev. 1.0, as the design's sources cite it |
| SoC | i.MX 95: the bench board reads part MIMX9596XVZXNAC, Rev 2.0 (B0); UM12527 names MIMX9596AVZXNAC | [the bench record](../development/bench/frdm-imx95.md) (U-Boot); UM12527 §1.2 Table 1; the design, question 16 |
| Cores | up to six Cortex-A55, one Cortex-M33, one Cortex-M7; the M7 and M33 are two independent real-time domains | the design, section 2.1 (UM12527 §1.2 Table 1, §2.1) |
| The M7 | up to 800 MHz; 512 kB of TCM with ECC; 32 kB + 32 kB I/D cache, FPU, MPU and NVIC | the design, section 2.1 (IMX95CEC Table 1, Figure 3) |
| Console | LPUART7 at `0x42690000`, interrupt 68, on GPIO_IO36/37 at ALT2; its clock is enabled and its pads routed by SCMI requests to the System Manager | `src/hal/cortex-m/imx95/soc_regs.h`, `boards/frdm-imx95-m7/board_profile.h`, #474; our image has not shown output on it |
| Watchdog | WDOG5, WDOG32 on the 32 kHz LPO | the design, section 9.4, question 17; **to confirm against IMX95RM** |
| Ethernet | two RGMII Gigabit ports and a 10 GbE SlimSAS, every PHY on ENET2's MDIO; which the M7 may own is open | the design, section 3 (UM12527 §2.18), question 14 |

## The port

What `boards/frdm-imx95-m7/` and `src/hal/cortex-m/imx95/` set. A SoC value is
TO CONFIRM against IMX95RM unless the board read confirmed it or the file that
states it cites a source (the design, sections 9.4 and 9.4.1).

| | | Source |
|---|---|---|
| Architecture | `CPU := cortex-m7`: the M7 is ARMv7E-M with **no TrustZone-M**, so isolation on it is its MPU and the SoC's resource domain controller (TRDC), which the System Manager configuration sets. IMX95CEC Table 1 says "Arm v8-M supporting Trustzone-M"; the ref ADR's decision 1 says Armv7E-M, which the build follows | `boards/frdm-imx95-m7/profile.mk`; the design, sections 1 and 2.1, question 2 (open) |
| Memory map | ITCM at M7 `0x00000000`: the application's 192 KiB from the ITCM's base (AHAB alone, #1440 slice 8: no tfw-boot region), the platform block in the last 4 KiB at `0x0003F000`; DTCM at `0x20000000`: `.data`, `.bss`, the stack, the reset marker and the handoff block. The A55 sees the ITCM at `0x203C0000` and the DTCM at `0x20400000` (Linux's `imx_rproc.c`, as the design cites it; no file here holds them). TCM is RAM, so nothing survives a power cycle | `boards/frdm-imx95-m7/profile.mk`, `board_profile.h` (`TFW_APP_REGION_*`, `TFW_CM_PLATFORM_BASE`); the design, section 9.1; **to confirm against IMX95RM** (question 1) |
| Loaders | the boot container (AHAB, trusted-imx95's) or Linux's remoteproc on the A55. Remoteproc is development-only (#50, question 7), so only the default image carries the empty remoteproc resource table. The `IMX_BOOT=1` image leaves `rsc_table.c` out, and its `.resource_table` is empty (#50) | `profile.mk` (`BOARD_HAL_OPTIONAL`); `scripts/test_provenance.py` (`ItcmSlotBoard`); the design, sections 9.1 and 9.2 |
| Boot-container image | Every build links the application at ITCM `0x00000000` and measures it from there (#1440 slice 8). That is where the System Manager loads the container's M7 image and starts it from the vector. `IMX_BOOT=1` (#473) is the same layout without the resource table. make tracks no flag, so this build takes its own `BUILD_DIR` (`make BOARD=frdm-imx95-m7 IMX_BOOT=1 BUILD_DIR=build/imx95-imxboot firmware`). It is refused in the default `build/`, and an `IMX_BOOT` other than 0 or 1 is refused. The container itself is trusted-imx95's | `profile.mk` (`IMX_BOOT`); `scripts/test_provenance.py` (`ItcmSlotBoard`); the design, R12 |
| Clock | `TFW_CM_CPU_HZ` 800 MHz; the LPUART root at 24 MHz | `board_profile.h`; the design, section 9.4; **to confirm against IMX95RM** |
| Clocks, pins, power | none set by us: the System Manager on the M33 owns them, reached over SCMI. At start-up the image asks, as agent 0, for LPUART7's clock (146) and then for the console's pads (`console_pins.c`); if either is refused the console stays off. This is host-tested and has not run on the board. The ids are `TFW_IMX95_SCMI_*`, from trusted-imx95's `system-manager/m7-scmi.txt`, which lists no reset id (question 21). `hsm_port.c`'s A1 and A2 actions use the client too, linked only with `HSM=1` (the `soft:HSM=1` row) | `board_profile.h`; `profile.mk` (`HSM`); the design, sections 9.3 and 9.6 |
| Crypto tier | `BOARD_TIERS := soft ele`: `CRYPTO=ele` links the EdgeLock Enclave provider (`src/crypto/ele/`, tier `TFW_CRYPTO_SOC_ENCLAVE`), built and not run; its init refuses while the MU base is zero (#1440) | `profile.mk`; the design, section 4 |
| Writing the board | nothing is flashed: the image is loaded into TCM | `profile.mk` |

## The enclave tier

`CRYPTO=ele` links the same commands as the soft image. `ATTEST_CERT` and
`ATTEST_CSR` are in neither (`board_profile.h`), nor are the operator session
and the OTA commands (`profile.mk` names no `OTA_STORE`), and all of them answer
`TFW_ERR_UNKNOWN_CMD`. `PROVISION=1` is refused: the
enclave makes its key at each start, so there is nothing to provision
(`ARCH_PROV_BACKEND_ele := none`).

The messaging unit's base, `TFW_IMX95_ELE_MU_BASE`, is zero until question 3
is answered. Until then `tfw_crypto_init` refuses and sends nothing, and:

| | Answer while the enclave is not up |
|---|---|
| `CAPS` | crypto tier `TFW_CRYPTO_NONE`, no algorithm |
| `ATTEST` | `TFW_ERR_CRYPTO`: the evidence cannot be signed |

With the enclave up, the tier is `TFW_CRYPTO_SOC_ENCLAVE` and the one algorithm
is ES256. `tfw_crypto_verify_image`, the OTA gate's signature check, asks the
enclave under the key in the image's own slot (`boot/verify/p256_key_slot.c`),
once the slot's SHA-256 is `pubkey_hash` of the platform block at `0x0003F000`.
The slot is built erased: until the key and the block are provisioned, or while
the enclave is not up, every image is refused (`src/crypto/ele/provider.c`,
`src/core/ota_gate_imx95.c`). Host-tested against the model enclave, not run on
the board.

## tfw-boot

Not built for this board. The row's plan (`docs/plans/1440.md`, slice 8)
takes AHAB alone: the boot container's AHAB verifies the M7 image and the
System Manager starts it, so `profile.mk` reserves no tfw-boot region (no
`BOOT_*`), `board_profile.h` sets `TFW_BOOT_REGION_SIZE` to 0, board-check's
`mimx9596-m7` (`scripts/board-check.py`, `PARTS`) has no `boot_end`, and `mk/boot.mk` has no row for the board.

## Security facilities

| | | Source |
|---|---|---|
| TrustZone-M on the M7 | none (ARMv7E-M, above); question 2 open | the design, section 2.1 |
| Isolation of the M7 | its MPU, and the TRDC as the System Manager configuration sets it | the design, sections 1 and 6 |
| Hardware root | the EdgeLock Enclave; NXP's firmware | the design, section 4 |
| Secure boot | AHAB: the ROM and the ELE authenticate the container that holds the M7 image | the design, section 2.2 |
| Key tier | the enclave, `TFW_CRYPTO_SOC_ENCLAVE` (5, `include/tfw/types.h`); the provider `src/crypto/ele/provider.c` (session, key store, key management, a volatile P-256 key, sign, verify, random) is host-tested on a model of the messaging unit (`test/unit/test_imx95_ele_mu.c`, `test/unit/test_ele_crypto_provider.c`), and is built in the `ele` row, not run until questions 3 and 4 are answered | `profile.mk` (`BOARD_TIERS`); the design, sections 4 and 9.7 to 9.13 |
| Whether the M7 has a route to the enclave | open | the design, question 3 |

## Feature matrix

One line per row of `docs/SPEC.md`'s table, in its order; "SPEC" is the
row's status there. Every row that applies to this board is **not run**: the
board is queued after #535 and #536, and trusted-imx95 must first
give the M7 its logical machine, console and boot-container slot
(`docs/cortex-m/engineering.md`, Remaining work, item 1). "Evidence" is what
exists off the board. A row that is not this board's says why.

| Row | SPEC | Status | Evidence | Issue |
|---|---|---|---|---|
| `wire-protocol` | in progress | not run | over LPUART7 only; LPUART host-tested on the register model | #49 |
| `device-capabilities` | in progress | not run | GPIO, UART, watchdog and pulse timing (`PULSE_IN`, `PULSE_CAPTURE`, on SysTick) linked by default; PWM on a TPM, the SAR ADC, I²C on an LPI2C and tone on a GPT built only in their opt-in rows (`soft:PWM=1`, `soft:ADC=1`, `soft:I2C=1`, `soft:TONE=1`), host-tested on register models, and answering unsupported until their bases are known (PWM also until the pad handoff, `TFW_IMX95_PWM_PAD_HANDOFF`) (the design, question 17); EEPROM, SPI and 1-Wire not linked | #49 |
| `boards` | shipped | not run | `test/unit/test_board_frdm-imx95-m7.c`; `make board-sweep` | #49 |
| `dice-attestation` | shipped | not run | soft tier only; the enclave provider built in the `ele` row and host-tested (`test/unit/test_ele_crypto_provider.c`), its init refusing until questions 3 and 4 are answered | #49 |
| `secure-boot` | shipped | not run | no tfw-boot row; AHAB alone (#1440 slice 8), the container is trusted-imx95's | #49 |
| `device-provisioning` | in progress | not run | nothing board-specific built | #49 |
| `host-sdk` | in progress | not this board's | host side; reaches the board over the wire protocol | — |
| `xkms-adapter` | in progress | not this board's | the AVR backend for go-xkms | — |
| `ethernet-transport` | in progress | not this board's | the AVR boards' W5x00 transport; the M7's Ethernet is the design's question 14 | — |
| `cortex-m` | in progress | not run | built in CI's `make firmware BOARD=frdm-imx95-m7 (toolchain image)` step; QEMU has no i.MX 95 (the design, section 9.5) | #161 |
| `stm32h5` | in progress | not this board's | another Cortex-M board | — |
| `secure-element-se05x` | future | not this board's | an element tier; this board's key tier is the enclave | — |
| `optiga-trust-m` | in progress | not this board's | an element tier; this board's key tier is the enclave | — |
| `rp2350` | in progress | not this board's | another Cortex-M board | — |
| `nrf54l15` | in progress | not this board's | another Cortex-M board | — |
| `mcxn947` | in progress | not this board's | another Cortex-M board | — |
| `optee-trustzone` | in progress | not this board's | a TrustZone-A secure world on QEMU `virt`; on the i.MX 95 that world is the BSP's | — |
| `optee-vault-ta` | in progress | not this board's | runs on `optee-trustzone`'s QEMU `virt` stack | — |
| `esp32` | in progress | not this board's | another architecture port | — |
| `esp32-p4` | in progress | not this board's | another board | — |
| `imx95` | in progress | not run | board as data, SoC HAL, SCMI and the enclave provider built and host-tested (the design, section 10) | #49 |
| `hsm-self-defence` | in progress | not run | the SUIT reader, payload reader and decision engine on the host (`make host-test`), and the wire commands `0x76` to `0x7A` and `0x7C` (`HSM_RECORD_READ`) in tfwsim-atecc608a (`make sdk-test`); the M7's port, `src/hal/cortex-m/imx95/hsm_port.c`, host-tested (`test/unit/test_imx95_hsm_port.c`) and linked only in the `soft:HSM=1` row (`profile.mk`, `HSM`) | #50 |
| `device-security-event-evidence` | shipped | not this board's | carried by `xkms-adapter`, the AVR backend | — |
| `manifest-device-layers` | in progress | not run | nothing board-specific built | — |
| `application-sdk` | shipped | not run | applications are board-independent; nothing board-specific built | #49 |
| `ota` | in progress | not run | AHAB plus our trailer v1 and SUIT gate, for the running M7 to check at `OTA_ACTIVATE` (`BOARD_OTA_GATE_SRCS`, `src/core/ota_gate_imx95.c`), host-tested (`test/unit/test_imx95_ota_gate.c`); no image links it or an OTA command, since `profile.mk` names no `OTA_STORE` | #52 |
| `device-onboarding` | in progress | not run | nothing board-specific; the board supplies DICE evidence through `dice-attestation` | — |
| `public-surface-stability` | shipped | not this board's | repository-wide | — |
| `docs-match-main` | in progress | not this board's | repository-wide | — |
| `maintenance` | in progress | not this board's | repository-wide | — |
| `sbom` | planned | not this board's | repository-wide | #1675 |

## What this page bears on

- **The `imx95` row's wording.** It does not say who owns the A55's secure
  world. The proposed sentence is tracked in #537; `docs/SPEC.md` is not
  edited here.
- **The design's question 2.** The M7 is taken as ARMv7E-M with no
  TrustZone-M, which agrees with the ref ADR and the build and not with
  IMX95CEC Table 1.

## What is not verified

An earlier M7 image was started on the board, with its console silent; the
present image has not run there. The watchdog, the M7's interrupt lines, the
clocks, the ITCM alias, the pads and the LPUART register offsets come from
secondary sources and are **to confirm against IMX95RM**. The board read
confirmed the GPIO1 to GPIO5 and TPM bases, and the SCMI MU base cites IMX95RM.
The first bench slice (the design's slice 8) records the board's factory state
first and reads IMX95RM before it relies on any of them.
