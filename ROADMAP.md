# Roadmap

> **Status: REFERENCE** · Last verified: 2026-12-12
> What is complete and what remains, in milestone order. Features and requirements: [docs/SPEC.md](docs/SPEC.md); an issue marked closed is closed on the forge while its row may still be open.

## Mission

Bare-metal firmware for the trusted platform: one wire protocol, one Go SDK. Devices prove what they are (DICE) and enroll into the platform. AVR first.

## Milestones

- [Dev complete](../../milestone/35) — RC — 2026-11-11

## Complete

- **wire-protocol** — wire constants under the new names, CAPS pin descriptor, board-id registry — [#3](../../issues/3), [#12](../../issues/12) — done
- **device-capabilities** — architecture-neutral structure, HAL free of AVR types, reset cause, lint gates — [#21](../../issues/21), [#9](../../issues/9), [#10](../../issues/10), [#13](../../issues/13) — done
- **boards** — `ARCH` from the board profile; ATmega328P, ATmega2560, ATmega32U4, ATtiny85 — [#8](../../issues/8), [v0.3.0-alpha](../../releases/tag/v0.3.0-alpha) — done
- **secure-boot** — boot geometry and timing from the board, `boot.mk` freed of AVR-only flags; P-256 verify on every row, the 2560 soft base row fit at 303 s per boot — [#11](../../issues/11), [#25](../../issues/25) — done
- **dice-attestation** — DeviceID possession ADR, `ATTEST_CSR` (0x64) — [#6](../../issues/6), [#30](../../issues/30) — done
- **device-provisioning** — provisioning commands and `tfwprov` — [v0.3.0-alpha](../../releases/tag/v0.3.0-alpha) — done
- **host-sdk** — `tfw_` rename, `Device.AttestCSR`, host rebuild on header change, `sdk/go` — [#2](../../issues/2), [#31](../../issues/31), [#29](../../issues/29), [sdk/go/v0.3.0-alpha](../../releases/tag/sdk/go/v0.3.0-alpha) — done
- **application-sdk** — the application interface for `trusted-firmware-<application>` repositories: APP_INFO, the evidence claims, the update hooks and APP_CMD — [#51](../../issues/51) closed — done
- **public-surface-stability** — the wire protocol, the host SDK and CLI, the image and provisioning formats, the persistent layouts and the evidence listed with versions; additive-only from the platform's version 1 freeze; guarded by the SDK export check, recorded frames, golden images and an update-from-previous run — [docs/public-surfaces.md](docs/public-surfaces.md), [#1547](../../issues/1547) closed — done

## Now

- **ethernet-transport** — the wire protocol over a W5100 or W5500 on the Nano and the Mega 2560, the 328P only with a secure element (owner ruling 2026-10-17 (m522), item 79; its soft-crypto Ethernet node is withdrawn); closes AVR — [#55](../../issues/55) — open
- **xkms-adapter** — the AVR backend registered through go-xkms's hook, finalize through `Device.AttestCSR`; AVR enrollment into go-trusted-platform through the adapter; downstream migration to the adapter; the physical-board enrollment run, the AVR gate verified at the soft tier on the Mega 2560 (2026-10-29); the row stays open in SPEC until its enrollment, migration and board-run requirements are recorded as met — [#28](../../issues/28), [#20](../../issues/20), [#19](../../issues/19), [#7](../../issues/7), all closed — open
- **maintenance** — a permanent row: dependency updates and CI configuration, worked on `row/1045-maintenance`; no Dev complete milestone, never gates a release (owner ruling 1234) — [#1045](../../issues/1045) closed, [#615](../../issues/615) — open
- **esp32-p4** — ESP32-P4 on a PoE Ethernet board, on Espressif's QEMU until the board arrives — [#48](../../issues/48) — open
- **esp32** — the ESP-IDF architecture port, the ESP32-P4 first; ADR: ESP-IDF integration boundary and transport; the port, the boot HAL, the leak gate and both QEMU machines landed, what remains needs hardware or another row ([docs/esp32/engineering.md](docs/esp32/engineering.md#remaining-slices)) — [#23](../../issues/23) closed, [#16](../../issues/16), implemented by [#48](../../issues/48) — open
- **ota** — signed whole-image updates with rollback, from go-trusted-platform's control plane; the ESP32-P4 soft tier's trial, confirm and roll back rows are not applicable (owner ruling 1243, [#563](../../issues/563)); network and serial OTA on the AVR boards — [#52](../../issues/52), [#75](../../issues/75) — open
- **imx95** — i.MX 95 Cortex-M7 on the FRDM-IMX95-PRO, the cortex-m reference part; landed, host and CI build only: the board as data (id `0x41`, provisional) and its TCM map, the SCMI client, the M7 console on LPUART7 (owner ruling 1243, [#474](../../issues/474)), RGPIO and WDOG5 on a register model, and the enclave's message layer; waits: the run on the board, the EdgeLock key tier, AHAB and the OTA gate ([imx95-design.md](docs/multi-arch/imx95-design.md), Row status) — [#1440](../../issues/1440); [#49](../../issues/49) closed — open — blocked on vendor documents (the i.MX 95 Reference Manual and Security Reference Manual: the run on the board, the EdgeLock key tier, AHAB), deferred by the owner (ruling 2111, 2026-12-21); the parts that do not need them continue

## Next

- **cortex-m** — the Cortex-M architecture ports, Cortex-M7 and Cortex-M33 first: the generic HAL and boot-HAL port on QEMU mps2-an505 ([#161](../../issues/161)), first slice landed (P-256 soft boot, `make integration-test-cortex-m` in CI), then hardware in the order SE052F, i.MX 95 M7, STM32H5 (ruling 269); ADRs: the Cortex-M reference part and CI emulation target, and the Cortex-M trust model and its relation to TF-M, ungated, decided against the STM32H573I-DK and nRF54L15-DK (ruling 269); the M33 secure world on TF-M with our DICE partition is [#608](../../issues/608) — [#22](../../issues/22) closed, [#14](../../issues/14), [#15](../../issues/15) — open
- **stm32h5** — STM32H5, the second Cortex-M target, with the SE052F as the reference trusted device; onboarding ADR [#126](../../issues/126) and the P4's composed vendor-boot proof [#79](../../issues/79) (ruling 269) done; the board as data (id 0x43) and the boot-only flash driver landed — [#570](../../issues/570), [docs/multi-arch/](docs/multi-arch/architecture.md) — open — blocked on vendor documents (ST reference manual RM0481 and datasheet DS14121: register behaviour they alone state), deferred by the owner (ruling 2111, 2026-12-21); the parts that do not need them continue
- **rp2350** — RP2350 on the Pico 2 W; onboarding ADR [#128](../../issues/128) done; the AVR gate (#7) is lifted for it — [docs/multi-arch/](docs/multi-arch/architecture.md) — open
- **mcxn947** — MCXN947 on the FRDM-MCXN947: the application builds for board id 0x46 on the MCXN94x HAL (soft tier, CI build step, host tests); tfw-boot's row, polled UART and ROM-API flash writer added (host tests); next: the boot's measured fit, the open board-page items and a run on the board — [#426](../../issues/426), [docs/boards/frdm-mcxn947.md](docs/boards/frdm-mcxn947.md) — open — blocked on vendor documents (the NXP MCXNx4x Reference Manual or UM12018: the values the SDK does not settle), deferred by the owner (ruling 2111, 2026-12-21); the parts that do not need them continue
- **optee-vault-ta** — the vault TA for go-enclave's arm-trustzone backend: store, fetch and wipe by handle, secure-world RAM only, configurable heap (owner ruling 586); kept in trusted-firmware as its TrustZone-A component, an OP-TEE client, not a Cortex-A port (owner rulings 771 and 840, 2026-11-17); access model (a) of owner ruling 1876 landed, built and run on the QEMU guest in CI; open until go-enclave runs its backendtest against the vault — [#1389](../../issues/1389) — open

## Later

- **device-security-event-evidence** — the device's security-event record bound as a Detached Submodule Digest in the device-signed EAT evidence, carried by the xkms adapter; the format is go-xkms's row of the same name — [#283](../../issues/283), [go-xkms #1765](../../../go-xkms/issues/1765) — open
- **manifest-device-layers** — the device's UCCS evidence names each measured layer (boot stage, firmware, application and any further layer) with its measurement, and the type of its hardware root, for go-xkms's `hardware-root-endorsement` row to appraise; claim keys, version and layout wait on the owner — [#1555](../../issues/1555), [docs/manifest-device-layers/](docs/manifest-device-layers/engineering.md) — open
- **docs-match-main** — the SPEC statuses, every `docs/<feature>/` folder, the README, the API and SDK reference and the operator guides describe what main does today — [#1691](../../issues/1691) — open

## Future

- **secure-element-se05x** — the SE052F element tier; the AVR gate ([#7](../../issues/7), closed) never waited on the element — [docs/multi-arch/](docs/multi-arch/architecture.md) — open
- **hsm-self-defence** — i.MX 95 M7 tamper-response enforcement under tenant-signed policies — [#50](../../issues/50) — open — blocked on vendor documents (the i.MX 95 Reference Manual and Security Reference Manual), deferred by the owner (ruling 2111, 2026-12-21); the parts that do not need them continue
- **optiga-trust-m** — the OPTIGA Trust M element tier; next: the provider (signing, the element tier's board and config) on the read-only command layer in `src/crypto/optiga/`; the AVR gate (#7) is not lifted for it — [docs/multi-arch/](docs/multi-arch/architecture.md) — open
- **nrf54l15** — nRF54L15 on the nRF54L15-DK; docs-only onboarding ADR [#129](../../issues/129); port: the board builds on the generic cortex-m HAL and tfw-boot's soft row builds, neither run on the board yet; next the KMU and TrustZone; outside the fixed hardware order — [#17](../../issues/17), [docs/multi-arch/](docs/multi-arch/architecture.md) — open
- **optee-trustzone** — OP-TEE / Arm TrustZone-A: the trusted-firmware side of a TrustZone-A secure world (owner ruling 2026-10-15, go-enclave #206); no milestone, no lane; go-enclave owns its arm-trustzone row — open
- **device-onboarding** — DICE-only devices enroll by device profile through the adapter seam; T1 (`tfwprov --record`) and T2 done, T3 and T4 wait on the owner — [#53](../../issues/53) — open

## Dependencies

- go-xkms tags the backend registry hook — done; `xkms/go.mod` requires go-xkms v0.65.0-alpha.
- Here: [#28](../../issues/28) phases B and C, tagged `xkms/v0.2.0-alpha` — done, #28 closed.
- go-quicbaas registers the adapter in its composition — [go-trusted-platform#771](../../../go-trusted-platform/issues/771), [go-xkms#1440](../../../go-xkms/issues/1440).
- go-xkms removes its AVR backend — [go-xkms#1439](../../../go-xkms/issues/1439).
- go-quicbaas drops its indirect require — [go-quicbaas#1185](../../../go-quicbaas/issues/1185).
- go-xkms profiles the possession CSR and verifies the DICE evidence — [go-xkms#1441](../../../go-xkms/issues/1441).
- go-trusted-platform enrolls devices — [go-trusted-platform#696](../../../go-trusted-platform/issues/696), [go-trusted-platform#772](../../../go-trusted-platform/issues/772).
- Downstream: go-xkms and go-trusted-platform import `sdk/go`, so it keeps zero in-house dependencies.
- Downstream: `v0.5.0-alpha`, the first repository tag that carries the OP-TEE TA's `SEAL` and `UNSEAL` (#288, landed in #327 on 2026-11-08, after v0.4.2-alpha) for go-xkms's sealed blob. `sdk/go/v0.5.0-alpha` is tagged and `xkms/go.mod` requires it; the repository tag `v0.5.0-alpha` waits for a green main and the release checklist, no release lane yet.
- Standards watch: draft-ietf-suit-manifest, pinned -37 — `src/core/suit.c`, `tools/suit-emit/`.
- Standards watch: draft-ietf-suit-mti, pinned -23 — `src/core/suit.c` (the ES256 profile's authentication half).
