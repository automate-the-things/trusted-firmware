# ADR: one MCU attestation path, TCG DICE through device-attest-01 in the secure world

> **Status: NORMATIVE** · Scope: trusted-firmware (the MCU secure worlds and their evidence); go-xkms (what it verifies, seam only) · Last verified: 2026-12-23
> Conflicts with this document are defects. Fix them here first.

Decision status: ACCEPTED. Issue: #586. SPEC rows: `stm32h5`, `cortex-m`,
`esp32-p4`. Related: ADR #15
([`../cortex-m/adr-trust-model-vs-tf-m.md`](../cortex-m/adr-trust-model-vs-tf-m.md#what-is-decided)),
the STM32H573I-DK onboarding ADR
([`adr-stm32h573i-dk-onboarding.md`](adr-stm32h573i-dk-onboarding.md)), board
pages [`../boards/stm32h573i-dk.md`](../boards/stm32h573i-dk.md),
[`../boards/nucleo-h563zi.md`](../boards/nucleo-h563zi.md),
[`../boards/nrf54l15-dk.md`](../boards/nrf54l15-dk.md),
[`../boards/esp32p4-poe.md`](../boards/esp32p4-poe.md).

The `stm32h5` and `esp32-p4` rows in [`../SPEC.md`](../SPEC.md)
cite this ADR. Slices (a) to (c) below are built and tested in simulation and
on the host; none of them has run on a board ("Implementation slices").

## Context

The `stm32h5` row left one design decision open: ST's Secure Manager as the
secure world, with its PSA attestation token verified by go-xkms's EAT path,
or our own TrustZone firmware. ADR #15 carried the same choice as its open
questions 2 (vendor secure worlds) and 4 (the PSA token), and the
STM32H573I-DK onboarding ADR as its open questions 1, 2 and 5. Each MCU family
otherwise risked its own attestation path: a PSA token on the H5, Nordic's
TF-M on the nRF54L, the HMAC peripheral on the ESP32, the element tier on AVR.

## Decision

One attestation path for every MCU: TCG DICE evidence through go-xkms
device-attest-01 (the dice format of draft-ietf-acme-device-attest-10), with
the DICE layer and the DeviceID and alias keys inside the secure world.

- On the STM32H5 and the nRF54L15 the secure world is ADR #15's (b1):
  upstream TF-M Profile Medium, with our DICE layer (the CDI, the DeviceID key
  and the alias key) as an Application RoT partition. The secure world is
  built on TF-M, not a secure monitor written from scratch. TF-M is built
  without its Initial Attestation partition, or with it present but not
  exposed to the non-secure side.
- No vendor secure world (not ST's Secure Manager), no PSA token and no PSA or
  EAT verifier.
- On the ESP32-P4: ESP-TEE once ESP-IDF supports the P4, otherwise the current
  HMAC-peripheral design.
- No firmware TPM on microcontrollers.

### Per MCU

| MCU | Secure world | DICE layer and keys |
|---|---|---|
| STM32H5: NUCLEO-H563ZI and STM32H573I-DK | upstream TF-M Profile Medium; not ST's Secure Manager | our DICE layer, an Application RoT partition in TF-M, holds: the CDI derived from the UDS and the measurement of the next layer, the DeviceID key and the alias key. None of them is exported to the non-secure side, which reaches them only through the partition's PSA client calls over TF-M's non-secure-callable (NSC) veneers |
| nRF54L15 | upstream TF-M Profile Medium, as on the H5 | the same DICE partition, with the keys held through the part's Key Management Unit (KMU) |
| ESP32-P4 | ESP-TEE, once ESP-IDF supports the P4 | until then the current HMAC-peripheral design ([`../esp32-p4/architecture.md`](../esp32-p4/architecture.md)): the CDI from the eFuse UDS through the HMAC peripheral |
| every MCU | no firmware TPM | |

### Verifier side

The evidence is the dice format of draft-ietf-acme-device-attest-10, verified
by go-xkms's device-attest-01. The device signs the same three fixed structures
and carries `tcg-dice-UCCS-evidence` in the alias certificate, as
[`../dice-attestation/architecture.md`](../dice-attestation/architecture.md)
describes. No PSA token verifier and no EAT verifier is added for this path.

## Consequences

Rejected:
- ST's Secure Manager as the secure world on the STM32H573I-DK, and with it the
  export-controlled access kit and its licence check (onboarding ADR open
  question 5).
- ST's factory device certificate as the identity root; the DeviceID is ours,
  derived in our secure world. Whether the part carries such a certificate
  stays a hardware fact on the board page, not a dependency.
- The PSA attestation token and its verifier on go-xkms's EAT path (ADR #15
  open question 4), and the IAK-to-DeviceID binding that would have needed.
- Our own TrustZone-M secure monitor on the STM32H5 and the nRF54L15 (ADR #15's
  option (a)): the secure world is upstream TF-M.

Stays:
- The existing DICE work: the TCB info, the three template builders, the UCCS
  evidence and the device-attest-01 alias
  ([`../dice-attestation/architecture.md`](../dice-attestation/architecture.md)).
- The AVR path, unchanged.
- The ESP32-P4's current HMAC-peripheral design, until ESP-TEE supports the P4.
- The hardware facts on each board page.

## Implementation slices

- (a) The STM32H5 TrustZone-M secure/non-secure split and NSC veneers, in
  simulation and host tests.
- (b) The secure-world DICE layer (CDI, DeviceID key, alias key) behind the NSC
  API, host-tested.
- (c) device-attest-01 dice evidence from the H5, checked against go-xkms in a
  host test.
- (d) The same on the STM32H573I-DK on hardware; probe-dependent (J-Link or
  Raspberry Pi Debug Probe).
- (e) The nRF54L15 with the KMU; probe-dependent.
- (f) ESP32-P4 HMAC-peripheral evidence in the dice format, with ESP-TEE gated
  on ESP-IDF support for the P4.

Where each stands:

- (a) is TF-M's own secure/non-secure split. Row #590's TrustZone-M split
  (`src/hal/cortex-m/tz/`) is built for QEMU mps2-an505 and the NUCLEO-H563ZI
  map; what it is kept for is settled in row #608's slices.
- Row #608 carries the TF-M slices. Its DICE partition (`src/tz/tfm/`) is (b).
  `make tfm-secure BOARD=stm32h573i-dk` builds TF-M's BL2 and secure image with
  the partition, in CI's `tfm-secure` job; the STM32H573I-DK is the only board
  with a `TFM_PLATFORM`. The image has not been flashed
  ([`../boards/stm32h573i-dk.md`](../boards/stm32h573i-dk.md#upstream-tf-m)).
- (c) is the host test `xkms/avr/tz_partition_attest_test.go`: go-xkms
  device-attest-01 accepts the partition's evidence and refuses it for another
  challenge, another UEID and a changed alias certificate.
- (d) and (e) have not run on a board; the nRF54L15 has no KMU code.
- (f): the ESP32-P4's HMAC-peripheral DeviceID is built
  (`src/hal/esp32/crypto_hmac_p256.c`); no UDS is written to the board's eFuse,
  so it has not run there. ESP-TEE still waits on ESP-IDF.
