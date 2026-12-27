# Integration coverage by feature

> **Status: REFERENCE** · Last verified: 2026-12-24
>
> One row per feature row of [`docs/SPEC.md`](../../docs/SPEC.md): the make
> target that covers it end to end, and what that target covers. A feature with
> no integration test says so and names the check it does have.

An integration test here runs a real image on an emulator, or the real host
code against the firmware core built as a host program (`tfwsim`).

`make integration-test` runs `integration-test-simavr`, `integration-test-boot`,
`sdk-test`, `app-sdk-check`, `xkms-test`, `xkms-test-v1` and `xkms-e2e-soft` in
the integration image. `make integration-test-host` runs the same set without
the image.

| Feature | Target | What it covers |
|---|---|---|
| `wire-protocol` | `integration-test-simavr`, `sdk-test`, `integration-test-cortex-m-wire` | PING, CAPS and SYS_INFO on the ATmega328P image; the SDK against `tfwsim`, serial and TCP; the tfwctl suite on two Cortex-M images |
| `device-capabilities` | `integration-test-simavr`, `integration-test-cortex-m-wire` | digital, analog, SPI and I2C commands on the AVR image; the SPI, I2C, tone, pulse, 1-Wire and PWM rows on Cortex-M |
| `boards` | none | No integration test covers every board. `firmware-matrix` builds the AVR and Cortex-M boards, `esp32-build` the ESP32 ones, `board-sweep` checks each pin table on the host, `size-check` holds each budget |
| `dice-attestation` | `sdk-test`, `xkms-e2e-soft`, `integration-test-boot` | the evidence and certificate chain from `tfwsim`; enrolment of a soft root; attestation over TCP from the Mega's image |
| `secure-boot` | `integration-test-boot`, `integration-test-cortex-m`, `esp32-qemu-test` | a signed image boots; a tampered or wrongly signed one is refused; the AVR run also covers the anti-rollback floor |
| `device-provisioning` | `sdk-test` | `tfwprov` against `tfwsim-prov`: key commit, public key write and the device record. `esp32-qemu-test-esp32c3` runs the ESP32 provisioning image |
| `host-sdk` | `sdk-test` | the SDK, `tfwctl` and `tfwprov` against `tfwsim` |
| `xkms-adapter` | `xkms-test`, `xkms-test-v1`, `xkms-e2e-soft` | the adapter on simulated devices, with each alias template version; enrolment through device-attest-01 over serial and TCP |
| `ethernet-transport` | `integration-test-boot`, `sdk-test` | the W5100 and W5500 images under simavr: DHCP, staging and attestation over TCP; the TCP allow list on `tfwsim` |
| `cortex-m` | `integration-test-cortex-m`, `integration-test-cortex-m-wire`, `integration-test-cortex-m-tz` | verified boot and the wire suite on QEMU `mps2-an505` and `mps2-an500`; the TrustZone-M split on `mps2-an505`, which `integration-test-cortex-m` ends with |
| `stm32h5` | none | No integration test for the part. `firmware-matrix` builds its images and `host-test` runs its drivers on register models |
| `secure-element-se05x` | none | Future; no integration test |
| `optiga-trust-m` | none | No integration test. `host-test` runs the driver on a model, and `size-check` measures its rows |
| `rp2350` | none | No integration test. `firmware-matrix` builds it and `host-test` runs its host tests |
| `nrf54l15` | none | No integration test. `firmware-matrix` builds it and `host-test` runs its host tests |
| `mcxn947` | none | No integration test. `firmware-matrix` builds it and `host-test` runs its host tests |
| `optee-trustzone` | `integration-test-optee`, `integration-test-optee-xtest` | OP-TEE boots on QEMU and passes the xtest legs |
| `optee-vault-ta` | `integration-test-optee-tachk` | the vault trusted application's cases, run in the OP-TEE guest |
| `esp32` | `esp32-qemu-test` | on QEMU `esp32c3` and `esp32`: secure boot v2, the image gate, identity across resets, an OTA round with rollback and confirm |
| `esp32-p4` | none | No integration test: there is no QEMU run for the part. `esp32-build` with `BOARD=esp32p4-poe` builds its image |
| `imx95` | none | No integration test. `firmware-matrix` builds the M7 image and `host-test` runs its host tests |
| `hsm-self-defence` | `integration-test-cortex-m`, `sdk-test` | the `hsm-*` cases drive the tamper response on `mps2-an505`; the HSM commands on `tfwsim`. Nothing runs on the i.MX 95 |
| `device-security-event-evidence` | `sdk-test`, `xkms-test` | the simulator's alias certificate carries the record digest; the adapter returns the record and refuses a changed entry |
| `manifest-device-layers` | `sdk-test`, `xkms-e2e-soft` | the SDK reads each layer from the evidence vectors; the root type of a certificate through go-xkms's verifier |
| `application-sdk` | `app-sdk-check`, `app-firmware-check` | the example application built out of the tree and run on `tfwsim`; the application linked into a firmware image |
| `ota` | `integration-test-boot`, `integration-test-cortex-m-wire`, `esp32-qemu-test`, `sdk-test` | staging, trial, rollback and refusal on AVR; the store and two-slot rows on Cortex-M; `esp_ota` rounds; the host's OTA commands |
| `device-onboarding` | `xkms-e2e-soft` | the device side: a DICE-only device enrols through device-attest-01. No test here runs go-trusted-platform's control plane |
| `public-surface-stability` | none | No integration test. `api-doc-check` checks the SDK reference and `scripts/public_surfaces_check.py` the list of surfaces |
| `docs-match-main` | none | No integration test |
| `maintenance` | none | A standing row with no feature to test |
| `sbom` | none | Planned; no integration test. `sbom` writes the file |

`make hw-test` runs the wire suite, and `make hw-enroll` an enrolment, against a
real board. CI runs neither.
