# Device onboarding — engineering

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.
>
> Decision status: DRAFT; this repository's side is on main. Issue: #53 · SPEC
> row: `device-onboarding` (in progress).
>
> The tests that pin this repository's side of the onboarding seam, and the gaps
> that remain with their owners.

See [`architecture.md`](architecture.md) for the sequence, [`api.md`](api.md)
for what each test pins.

## The tests that pin the seam

Every row is in `make ci` (`integration-test-host`). The end-to-end rows run the real firmware compiled
for the host (`tfwsim`); the adapter's unit tests answer from a scripted device
and pin the adapter alone.

| Seam | Test | Target | Against |
|---|---|---|---|
| the record joins the baked serial to the element's key (steps 2–4) | `TestE2ERecordJoinsTheBakedSerialToTheElementsPoint`, `sdk/go/cmd/tfwprov/e2e_record_test.go` | `make sdk-test` | `tfwsim-prov`, the element tier linked as a provisioning image |
| the network block points the device at its endpoint (step 6) | `TestE2ENetcfgSetPointsTheDeviceAtTheWrittenEndpoint`, `sdk/go/cmd/tfwctl/e2e_netcfg_test.go` | `make sdk-test` | `tfwsim-atecc608a`, `--eth` |
| the network block's DHCP flag round-trips (step 6) | `TestE2ENetcfgSetDHCPRoundTripsThroughTheDevice`, `sdk/go/cmd/tfwctl/e2e_netcfg_test.go` | `make sdk-test` | `tfwsim-atecc608a` |
| the Ethernet link and its allow-list, the OTA ids among it (steps 7, 8, 11, 13) | `TestEthernet*` (`TestEthernetDeviceAdmitsTheOTAIdsOverTCP` for `0x68`–`0x6B`), `sdk/go/cmd/tfwctl/e2e_ethernet_test.go` | `make sdk-test` | `tfwsim-atecc608a`, serial and TCP side by side |
| the possession signature, `ATTEST_CSR` (step 13) | `TestFirmwareAttestCSR*`, `sdk/go/cmd/tfwctl/e2e_attestcsr_test.go` | `make sdk-test` | `tfwsim-atecc608a` |
| the adapter registers and constructs from a `*tfw.Device` (step 9) | `xkms/registration/registration_test.go`, `xkms/backends_avr_test.go`, `xkms/avr/factory_test.go` | `make xkms-test` | a scripted device |
| evidence and possession (steps 11, 13) | `xkms/avr/attestation_test.go`, `xkms/avr/possession_test.go` | `make xkms-test` | a scripted device |
| device-attest-01 and its refusals (steps 10–13) | `TestDeviceAttest*`, `TestPossessionSigner*`, `xkms/avr/device_attest_test.go` | `make xkms-test` | recorded `tfwsim` frames |
| enrolment end to end on the soft root (steps 9–13) | `TestSoftRootEnrollsThroughDeviceAttest01`, `xkms/e2e/soft_enroll_test.go`; `TestHardwareEnrollmentAdmitsASoftRootWhenAsked`, `TestEnrollTargetsTransportFromDevice`, `xkms/e2e/hw_enroll_test.go` | `make xkms-e2e-soft` | `tfwsim-auto`, no element on the bus |

What the tfwprov E2E checks, in order:

1. `--bake-eeprom --record` writes the `ueid`, and `tfwsim-prov` boots from the
   same `.eep`.
2. `--commit` onto a record that already holds a point is refused before the
   element is sent anything: both zones stay open and the record is unchanged.
3. `--commit --record` joins a `cnf.jwk` equal to `ProvPubKey(SlotDeviceID)`.
4. After a `RESET`, `ATTEST` evidence names the record's UEID and verifies under
   the record's key: the record and the evidence describe one device.
5. `--verify`, a second `--commit` and a bake of another serial leave the
   committed record unchanged.

`xkms/avr/device_attest_test.go` covers the refusals the verifier must make:
another UEID, another challenge or nonce, a request for another key, another
provisioned key, and an unprovisioned device. Its registry is a stand-in in the
test; the real one is go-trusted-platform's.

`make hw-enroll` runs `TestHardwareEnrollment`, from `xkms/e2e`, which
`make xkms-test` leaves out, against a
board on the bench, over serial or TCP
([hardware enrollment](../development/hardware-enrollment.md)). It is not in
`make ci`: CI has no board. `make integration-test-boot-enrol` rehearses the
same run without one, against the soft-root ATmega2560 under simavr.

## What no test here covers

- The registry ingesting the record, the resolver, and the device-facing
  endpoint: go-trusted-platform's (R1, R2), so its tests.
- A backend per accepted connection: go-quicbaas's (R3).
- The verifier and CSR builder themselves: go-xkms's (R5); the E2E runs them
  at the go-xkms version `xkms/go.mod` pins.
- The pre-provisioned ATECC608C: `tfwsim-prov` starts with a blank element, so
  the record test above covers a blank part's steps only (T4, below).

## Gaps and their owners

| Gap | Owner | State |
|---|---|---|
| T3 — the ATmega328P on hardware: its element image carries `ATTEST_CSR` (`boards/atmega328p/board_profile.h`), but no Nano has run it or enrolled | the bench | open: needs hardware ([hardware enrollment](../development/hardware-enrollment.md)) |
| T4 — the pre-provisioned ATECC608C provisioned to its slot map: DeviceID in slot 0 as shipped, the UDS in slot 6, the image-signing key in slot 15, counter 0 | this repo | the map is decided ([slot-map ADR](../device-provisioning/adr-trustflex-608c-slot-map.md#decision)). Not built: the slot lock (`0x7D`), the configuration read (`0x7E`) and `tfwprov`'s plan for the part ([what is left](../device-provisioning/engineering.md#the-slot-map)) |
| T4 on hardware: a read of a real part's configuration zone, with no write, then one part slot-locked and enrolled with `make hw-enroll` | the bench | open: not read yet; the slot locks are permanent and wait for the version 1 release candidate |
| T5 — application measurements beside the firmware's in the evidence | go-xkms (go-xkms#2933), then this repo's `manifest-device-layers` row; matching the profile from claim 273 is go-trusted-platform's | in a default image claim 273, in the alias certificate and in `ATTEST_CSR`, carries the application's 32-byte measurement where one runs, and the firmware's then stays in `ATTEST`'s `FWHash` (`src/caps/attest.c`), outside the DICE evidence, so SPEC requirement 5 (both measurements) is unmet; pinned by `TFWV_APPEV_WITH_UCCS` (`testdata/vectors.h`, `test/unit/test_uccs.c`; [application-sdk](../application-sdk/architecture.md)). An `ALIAS_UCCS_V3=1` image carries both, pinned by `test/unit/test_uccs_v3.c`, and go-xkms does not appraise it yet ([architecture.md](architecture.md#this-repositorys-own-open-items)) |
| R4 — a DICE device seam for go-xkms's ACME client; in its place, `diceElement` test glue in `xkms/e2e` | go-xkms | requirement ([architecture.md](architecture.md#requirements-on-other-repositories)) |
