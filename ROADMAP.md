# Roadmap

> **Status: REFERENCE** · Last verified: 2026-12-27
> What is complete and what remains, in milestone order. Features and requirements: [docs/SPEC.md](docs/SPEC.md); an issue marked closed is closed on the forge while its row may still be open.

## Mission

Bare-metal firmware for the trusted platform: one wire protocol, one Go SDK. Devices prove what they are (DICE) and enroll into the platform. AVR first.

## Milestones

- [Dev complete](../../milestone/3) — RC

## Complete

- **boards** — `ARCH` from the board profile; ATmega328P, ATmega2560, ATmega32U4, ATtiny85 — [#8](../../issues/8), [v0.3.0-alpha](../../releases/tag/v0.3.0-alpha) — done
- **secure-boot** — boot geometry and timing from the board, `boot.mk` freed of AVR-only flags; P-256 verify on every row, the 2560 soft base row inside its boot section — [#11](../../issues/11), [#25](../../issues/25) — done
- **dice-attestation** — DeviceID possession ADR, `ATTEST_CSR` (0x64) — [#6](../../issues/6), [#30](../../issues/30) — done
- **application-sdk** — the application interface for `trusted-firmware-<application>` repositories: APP_INFO, the evidence claims, the update hooks and APP_CMD — [#51](../../issues/51) closed — done
- **public-surface-stability** — the wire protocol, the host SDK and CLI, the image and provisioning formats, the persistent layouts and the evidence listed with versions; additive-only from the production release of the platform's version 1; guarded by the SDK export check, recorded frames, golden images and an update-from-previous run — [docs/public-surface-stability/](docs/public-surface-stability/engineering.md), [#1547](../../issues/1547) closed — done; planned: a list of approved breaks the guards read — [#2006](../../issues/2006)
- **device-security-event-evidence** — the device's security-event record bound as a Detached Submodule Digest under `a6` in the version-2 claims set, read over serial with `HSM_RECORD_READ` (0x7C) and carried beside the evidence by the xkms adapter; the format is go-xkms's row of the same name — [#283](../../issues/283) closed, [go-xkms #1817](../../../go-xkms/issues/1817) — done
- **wire-protocol** — the frames, their CRC and resync, the command ids and the status codes, pinned by literals; the golden vectors hold the C and Go codecs to the same bytes — [#1713](../../issues/1713) — done
- **host-sdk** — the codec, the transports, `tfwctl` and `tfwprov`, with no in-house dependency and no private key; tested against the firmware built for the host — [#1715](../../issues/1715), [#1995](../../issues/1995) — done

## Now

- **device-capabilities** — the pin and bus commands are on main; left: I²C is off until its first accepted command, which keeps its pins until reset ([#1806](../../issues/1806)), and the review points of the SPI pins — [#1712](../../issues/1712) — open
- **device-provisioning** — provisioning commands and `tfwprov` are on main; left: the review points of the UDS placement and of the command line ([#1714](../../issues/1714)), and the lock check and UDS placement of the Cortex-M boards with a soft-root `tfw-boot` — [#1902](../../issues/1902) — open
- **docs-match-main** — the SPEC statuses, every `docs/<feature>/` folder, the README, the API and SDK reference and the operator guides describe what main does today; left: the pages the issue lists — [#1691](../../issues/1691) — open
- **ethernet-transport** — the wire protocol over a W5100 or W5500 on the Nano and the Mega 2560, the Nano on its element tier only, on both chips; closes AVR — [#55](../../issues/55) — open
- **xkms-adapter** — the AVR backend registered through go-xkms's hook, finalize through `Device.AttestCSR`; AVR enrollment into go-trusted-platform through the adapter; downstream migration to the adapter; the physical-board enrollment run, the AVR gate verified at the soft tier on the Mega 2560; left: an enrolment run on a provisioned board, and go-quicbaas's composition of the adapter — [#1554](../../issues/1554), [#1841](../../issues/1841); [#28](../../issues/28), [#20](../../issues/20), [#19](../../issues/19), [#7](../../issues/7) closed — open
- **maintenance** — a permanent row: dependency updates and CI configuration, worked on `row/1045-maintenance`; no Dev complete milestone, never gates a release — [#1045](../../issues/1045); [#615](../../issues/615) closed — open
- **esp32-p4** — ESP32-P4 on a PoE Ethernet board; run on the board with no eFuse burned, and on Espressif's QEMU with the parts that need one — [#569](../../issues/569); [#48](../../issues/48) closed — open
- **esp32** — the ESP-IDF architecture port, the ESP32-P4 first; ADR: ESP-IDF integration boundary and transport; the port, the boot HAL, the leak gate and both QEMU machines landed, what remains needs hardware or another row ([docs/esp32/engineering.md](docs/esp32/engineering.md#remaining-slices)) — [#569](../../issues/569), [#1894](../../issues/1894); [#23](../../issues/23), [#16](../../issues/16) and [#48](../../issues/48) closed — open
- **ota** — signed whole-image updates with rollback, from go-trusted-platform's control plane; the ESP32-P4 soft tier's trial, confirm and roll back rows are not applicable ([#563](../../issues/563)); network and serial OTA on the AVR boards; left: the Cortex-M33 path, the hybrid signature and the open follow-ups — [#618](../../issues/618), [#1692](../../issues/1692), [#1807](../../issues/1807); [#52](../../issues/52), [#75](../../issues/75) closed — open
- **imx95** — i.MX 95 Cortex-M7 on the FRDM-IMX95-PRO, the cortex-m reference part; landed, host and CI build only: the board as data (id `0x41`) and its TCM map, the SCMI client, the M7 console on LPUART7 ([#474](../../issues/474)), RGPIO and WDOG5 on a register model, the enclave's message layer and the `ele` tier's provider; waits: the run on the board, the EdgeLock key tier's own address and DICE root, AHAB and the OTA gate ([imx95/engineering.md](docs/imx95/engineering.md), Requirements) — [#1440](../../issues/1440); [#49](../../issues/49) closed — open — blocked on vendor documents (the i.MX 95 Reference Manual and Security Reference Manual: the run on the board, the EdgeLock key tier, AHAB), deferred by the owner; the parts that do not need them continue

## Next

- **cortex-m** — the Cortex-M architecture ports, Cortex-M7 and Cortex-M33 first: the generic HAL and boot-HAL port on QEMU mps2-an505 ([#161](../../issues/161)), first slice landed (P-256 soft boot, `make integration-test-cortex-m` in CI), then hardware in the order SE052F, i.MX 95 M7, STM32H5; ADRs: the Cortex-M reference part and CI emulation target, and the Cortex-M trust model and its relation to TF-M, ungated, decided against the STM32H573I-DK and nRF54L15-DK; the M33 secure world on TF-M with our DICE partition is [#608](../../issues/608) — [#22](../../issues/22), [#14](../../issues/14), [#15](../../issues/15) closed — open
- **stm32h5** — STM32H5, the second Cortex-M target, with the SE052F as the reference trusted device; onboarding ADR [#126](../../issues/126) and the P4's composed vendor-boot proof [#79](../../issues/79) done; the board as data (id 0x43), the boot-only flash driver and the Ethernet MAC landed, and tfw-boot and the application ran on the STM32H573I-DK with TrustZone off; left: the TF-M image on the board and enrolment — [#608](../../issues/608), [#1891](../../issues/1891) ([plan](docs/plans/1891.md)); [#570](../../issues/570) closed, [docs/multi-arch/](docs/multi-arch/architecture.md) — open — blocked: vendor documents (ST reference manual RM0481 and datasheet DS14121: register behaviour they alone state); the parts that do not need them continue
- **rp2350** — RP2350 on the Pico 2 W; onboarding ADR [#128](../../issues/128) done; the application, tfw-boot's soft row and the signed bench set built in CI, not run on the board; the AVR gate (#7) is lifted for it — [#1893](../../issues/1893) ([plan](docs/plans/1893.md)), [docs/multi-arch/](docs/multi-arch/architecture.md) — open
- **mcxn947** — MCXN947 on the FRDM-MCXN947: the application builds for board id 0x46 on the MCXN94x HAL (soft tier, CI build step, host tests); tfw-boot's soft and enclave rows on a polled UART and the ROM-API flash writer, and the application's `CRYPTO=enclave` provider on the EdgeLock subsystem (host tests on register and ROM models); next: the open board-page items and a run on the board — [#426](../../issues/426), [docs/boards/frdm-mcxn947.md](docs/boards/frdm-mcxn947.md) — open — blocked on vendor documents (the NXP MCXNx4x Reference Manual or UM12018: the values the SDK does not settle), deferred by the owner; the parts that do not need them continue
- **optee-vault-ta** — the vault TA for go-enclave's arm-trustzone backend: store, fetch and wipe by handle, secure-world RAM only, configurable heap; kept in trusted-firmware as its TrustZone-A component, an OP-TEE client, not a Cortex-A port; the access model landed, built and run on the QEMU guest in CI; open until go-enclave runs its backendtest against the vault — [#1389](../../issues/1389) — open
- **manifest-device-layers** — the device's UCCS evidence names each measured layer with its measurement, and the type of its hardware root, for go-xkms's `hardware-root-endorsement` row to appraise; the layout decided in its ADR, the version-3 claims set built with `ALIAS_UCCS_V3=1`; left: eat_profile, the secure side, and version 3 on ESP-IDF and `HSM=1` images — [#1555](../../issues/1555), [docs/manifest-device-layers/](docs/manifest-device-layers/engineering.md) — open
- **hsm-self-defence** — i.MX 95 M7 tamper-response enforcement under tenant-signed policies; the SUIT reader, the payload reader, the decision engine and the wire commands run on the host, the engine and its loop on QEMU mps2-an505, nothing on the M7 yet — [#50](../../issues/50) — open — blocked: vendor documents (the i.MX 95 Reference Manual and Security Reference Manual); the parts that do not need them continue
- **optiga-trust-m** — the OPTIGA Trust M element tier: the I2C transport, the read-only command layer and the crypto provider (`CRYPTO=optiga`) in `src/crypto/optiga/`, host-tested; no board's tiers name it; the AVR gate (#7) is not lifted for it — [#1892](../../issues/1892), [docs/multi-arch/](docs/multi-arch/architecture.md) — open
- **nrf54l15** — nRF54L15 on the nRF54L15-DK; docs-only onboarding ADR [#129](../../issues/129); port: the board builds on the generic cortex-m HAL and tfw-boot's soft row builds, neither run on the board yet; outside the fixed hardware order; on hold by the owner — [#518](../../issues/518); [#17](../../issues/17) closed, [docs/multi-arch/](docs/multi-arch/architecture.md) — open
- **optee-trustzone** — OP-TEE / Arm TrustZone-A: the trusted-firmware side of a TrustZone-A secure world; the TA's `SEAL` and `UNSEAL` (#288) and `make optee-qemu` on QEMU `virt`; go-enclave owns its arm-trustzone row; left: its `backendtest` run against the TA ([go-enclave #549](../../../go-enclave/issues/549)) — [#1389](../../issues/1389); [#253](../../issues/253) closed — open
- **device-onboarding** — DICE-only devices enroll by device profile through the adapter seam; T1 (`tfwprov --record`) and T2 (`tfwctl netcfg`) done, T3 is in the ATmega328P's element image and waits on a hardware run; T4, the ATECC608C slot map, is open — [#55](../../issues/55), [#1895](../../issues/1895) ([plan](docs/plans/1895.md)); [#53](../../issues/53) closed — open

## Later

- **sbom** — signed CycloneDX SBOM per released artifact; licence check on every PR against `docs/licence-allowlist` — [#1675](../../issues/1675) — planned

## Future

- **secure-element-se05x** — the SE052F element tier; the AVR gate ([#7](../../issues/7), closed) never waited on the element — [docs/multi-arch/](docs/multi-arch/architecture.md) — open

## Dependencies

- go-xkms tags the backend registry hook — done; `xkms/go.mod` names the go-xkms version the adapter requires.
- Here: [#28](../../issues/28) phases B and C, tagged `xkms/v0.2.0-alpha` — done, #28 closed.
- go-quicbaas registers the adapter in its composition — [go-quicbaas#1664](../../../go-quicbaas/issues/1664), [go-trusted-platform#773](../../../go-trusted-platform/issues/773); [go-xkms#1492](../../../go-xkms/issues/1492) closed.
- go-xkms removes its AVR backend — [go-xkms#1491](../../../go-xkms/issues/1491) closed.
- go-quicbaas drops its firmware require — [go-quicbaas#2613](../../../go-quicbaas/issues/2613); [go-quicbaas#1188](../../../go-quicbaas/issues/1188) closed.
- go-xkms profiles the possession CSR and verifies the DICE evidence — [go-xkms#1493](../../../go-xkms/issues/1493) closed.
- go-trusted-platform enrolls devices — [go-trusted-platform#1095](../../../go-trusted-platform/issues/1095); [go-trusted-platform#698](../../../go-trusted-platform/issues/698), [go-trusted-platform#774](../../../go-trusted-platform/issues/774) closed.
- Downstream: go-trusted-platform imports `sdk/go`, so it keeps zero in-house dependencies.
- Downstream: the OP-TEE TA's `SEAL` and `UNSEAL` (#288) serve go-xkms's sealed blob.
- Standards watch: draft-ietf-suit-manifest, pinned -38 — `src/core/suit.c`, `tools/suit-emit/`.
- Standards watch: draft-ietf-suit-mti, pinned -23 — `src/core/suit.c` (the ES256 profile's authentication half).
