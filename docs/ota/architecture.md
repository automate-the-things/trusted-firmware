# OTA — architecture

> **Status: NORMATIVE** · Scope: trusted-firmware (image format, device side, `sdk/go` upload helper); go-trusted-platform, go-quicbaas, go-xkms and qrdb (seams only) · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

Decision status: ACCEPTED where the ADR's decisions are ACCEPTED; PROPOSED
where they are. Issue: #618. The SPEC row `ota` is `in progress`.

Decisions, their reasons and the measured flash are in
[adr-ota-image-format-and-trust.md](adr-ota-image-format-and-trust.md).
For the code on main: [engineering.md](engineering.md) (modules, gating,
tests), [api.md](api.md) (the wire and `sdk/go`) and [user.md](user.md)
(staging an image on a 2560).

OTA replaces the whole image, firmware and application together, with a signed
one, and never lowers its security version. It is A/B where the flash holds
two slots, and one internal slot with its backup in an external store where it
does not. Every board with a boot section
takes its image over the network (W5100 or W5500) and over serial. The new
image boots once on trial. The control plane confirms it after attesting the
device; if it does not, the device rolls back by itself, and recovery is another
OTA round.

This file holds the shape: who owns what, how an image travels, and what the
device does with it.

## Ownership

| Piece | Owner | This project's part |
|---|---|---|
| Image format: trailer v1 with the board id, its signed span, the measurement | trusted-firmware | owns it |
| The device's manifest profile (a SUIT subset, ES256) and the build's to-be-signed manifest | trusted-firmware | owns the profile and the encoder; signs nothing |
| Verifying an image before it runs, the anti-rollback floor, slots, the trial | trusted-firmware (`tfw-boot`), or MCUboot, ESP-IDF or the vendor boot ROM where a port composes one | owns it, or composes theirs |
| The upload helper: driving `OTA_*` on a device connection | trusted-firmware (`sdk/go`) | owns it |
| Which device gets which image, when, in which wave; pausing a rollout; the confirm after attestation | go-trusted-platform (fleet policy, rollout, control plane) | none: states the seam |
| The device-facing endpoint the device connects to | go-trusted-platform | none: states the seam |
| Image bytes and their signed SUIT envelope | go-quicbaas | none: states the seam |
| The signed CoRIM of each image | go-xkms (reference-values store), reached through go-quicbaas | none: states the seam |
| The image key and the manifest signer, per board id; CoRIM signing; appraisal of the post-update `FWHash` | go-xkms, reached through go-quicbaas | none: states the need |
| Placing the verification key in the element's slot | go-xkms's provisioning seam row; `tfwprov` writes the slot on the bench | the bench write |
| The permissions `ota.activate` and `ota.confirm` | qrdb (RBAC vocabulary), checked by go-trusted-platform | none: states the seam |

This project keeps no registry, store, update server or private key (CLAUDE.md
L1, L2). A gap in any of the other repos is reported against that repo, never
worked around here. The requirements on each repo are in the ADR, "Seams".

### Seams

| Owner | Seam | Issue |
|---|---|---|
| go-trusted-platform | `device-ota`: the device-facing endpoint delivers the image and sends `OTA_AUTH`, `OTA_ACTIVATE` and `OTA_CONFIRM` through `sdk/go`; control-plane confirm after attestation | to file |
| go-xkms | `firmware-reference-values`: each image's signed CoRIM in the reference-values store, keyed by board id, application and security version; re-exported by go-quicbaas | to file |
| go-quicbaas | each image and its signed SUIT envelope, keyed the same way, served through `sdk/go` | to file |
| go-xkms | the image key and manifest signer, one per board id; signing the authorization; the provisioning row that places the verification key in the element | to file |
| qrdb | `ota-permissions`: `ota.activate` and `ota.confirm`, tenant-scoped | to file |

### Firmware and application together

One image holds both. An application repository links one application into
one image, with no dynamic loading (row `application-sdk`). That gives one
trailer, one measurement, one security version, one floor and one trial. The
version for people is the application descriptor's, which `APP_INFO` reports.
The application's hooks are `tfw_app_before_update` before every installing
reset and `tfw_app_after_update` on the trial boot (`include/tfw/app.h`).
Neither confirms anything.

## Standards

Implemented precisely, nothing designed in their place (handbook
`documentation.md` §9). Each is on file in [`../reference/`](../reference/README.md).

| Part | Standard | On file |
|---|---|---|
| The manifest | SUIT manifest, the subset in ADR decision 3 | `draft-ietf-suit-manifest-38.txt` (pinned -38) |
| The manifest's algorithms | `suit-sha256-es256-ecdh-a128ctr`, authentication half; on a hybrid board also the HSS/LMS signature of `suit-sha256-hsslms-a256kw-a256ctr` (ADR decision 3, "Signature class per board") | `draft-ietf-suit-mti-23.txt` (pinned -23) |
| The manifest's and the authorization's signature | `COSE_Sign1`, detached payload; ES256; SHA-256 identifier | `rfc9052.txt`, `rfc9053.txt`, `rfc9054.txt` |
| The manifest's encoding | CBOR | `rfc8949.txt` |
| The image measurement | SHA-256 | `NIST.FIPS.180-4.pdf` |
| The rollback counter | `suit-manifest-sequence-number` (§8.4.2), equal to the trailer's `image_version`, the one security version boot compares (ADR decision 5) | `draft-ietf-suit-manifest-38.txt` |
| The measurement the control plane appraises before it confirms | TCG DICE, Layer 0 CDI over H(code) | listed, not copied (TCG licence) |

No standard covers the image container of a raw AVR flash image, so trailer v1
(ADR decision 2) is ours. Where a platform has a framework, the framework's own
format is composed instead (ADR decision 11): MCUboot's on the Cortex-M33 under
TF-M, ESP-IDF's app image on the ESP32-P4, AHAB's container on the i.MX 95 M7.
The CoRIM is not ours: go-xkms encodes and signs it and appraises `FWHash`
against it, and keeps it in its reference-values store, which go-quicbaas
re-exports. The device never parses one.

## Data flow

```
build (reproducible) ──► image + trailer v1 TBS (48 B) + SUIT manifest TBS
                              │  go-quicbaas ──► go-xkms: the board id's P-256 key,
                              │  hardware-backed; raw r‖s and COSE_Sign1 come back
                              ▼
                     signed image + signed SUIT envelope + signed CoRIM
                              │      (one measurement in all three)
                              ▼
     go-quicbaas (image, envelope) and go-xkms reference-values store (CoRIM)
                              │
   go-trusted-platform ───────┤ picks an image for (board id, application, profile)
   rollout                    │ checks the digest against the CoRIM and the envelope
                              ▼
device ──(opens TCP or serial)──► go-trusted-platform device-facing endpoint
                              │ auth session (AUTH_CHALLENGE, AUTH_RESPONSE; serial
                              │   only, then activate/confirm too, on AVR)
                              │ sdk/go upload helper: OTA_BEGIN, OTA_DATA…, OTA_END
                              │ OTA_ACTIVATE  (principal holds ota.activate)
                              ▼
device application: stage, gate (trailer, board id, floor, SHA-256, signature, manifest)
device boot:        copy or swap, evaluate (authoritative), one trial
                              │
device ──(reconnects)──► OTA_INFO, ATTEST ──► go-trusted-platform
                              │ appraises the new FWHash against the CoRIM
                              │ OTA_CONFIRM  (principal holds ota.confirm)
                              ▼
device: CONFIRMED ──next reset──► floor advances
```

- The device opens the connection; it never listens. That is the Ethernet
  transport's rule, and OTA does not change it.
- The host side of every `OTA_*` exchange is `sdk/go`, imported by
  go-trusted-platform. On a bench it is `tfwctl`, on a serial port or TCP.
- The device trusts the signature, the board id and the floor. The CoRIM is
  checked by the control plane before it sends an image, and by the verifier
  after the device reports the new `FWHash`. A device running an image outside
  the store fails appraisal at its next attestation and is never confirmed.

### The update sequence

Over the commands on main (`src/core/commands.def`, [api.md](api.md)):

1. go-trusted-platform reads `APP_INFO` (`0x06`) and `OTA_INFO` (`0x6C`).
2. It streams the sealed image with `OTA_BEGIN` (`0x68`, the total length),
   `OTA_DATA` (`0x69`) and `OTA_END` (`0x6A`), polling `OTA_STATUS` (`0x6B`).
   The stream is the image, a little-endian u16 length and the SUIT envelope,
   then trailer v1. On AVR the application stages
   it in the external store (#75); this leg also runs over TCP.
3. It sends `OTA_AUTH` (`0x6F`), the row key's 64-byte ES256 signature over
   the action, the measurement and the version, then `OTA_ACTIVATE` (`0x6D`).
   On the ATmega2560's element tier the application checks the manifest there,
   before it writes the authorization. The link this leg runs on:
   - **An AVR image that links the operator session** (the ATmega2560 with its
     element, and the ATmega32U4's element tier): serial only.
     `OTA_ACTIVATE` and `OTA_CONFIRM` need the session, which opens on serial
     alone, so over TCP they answer `TFW_ERR_AUTH_REQUIRED`
     (`tfw_auth_gate` in `src/core/ota_activate.c`; `src/proto/link_eth.h`).
   - **An AVR image without it** (the soft tier, and the ATmega328P, whose
     profile turns the session off): serial or TCP. The 328P links no
     `OTA_CONFIRM`, and no supported tfw-boot row of it installs a staged image.
   - **The ESP32's TCP wire** admits every command ([api.md](api.md)), so the
     leg runs there or on serial.

   The `OTA_AUTH` holds only on the connection it
   came on (`tfw_link_new_conn`), so the `OTA_ACTIVATE` it authorizes goes on
   the same one.
4. At the next reset tfw-boot checks the activate authorization, the trailer's
   board id, the image signature and the floor, copies or swaps the image in,
   arms the watchdog and boots it once on trial. The application calls
   `tfw_app_after_update`.
5. The control plane attests the device within the trial timeout
   (`TFW_OTA_TRIAL_TIMEOUT_S`, 60 s on every board that sets it) and appraises `FWHash`
   through go-quicbaas. If the appraisal passes it sends `OTA_AUTH` and
   `OTA_CONFIRM` (`0x6E`). The application writes the confirm request,
   `TFW_BOOT_CONFIRM_LEN` (75) bytes at EEPROM `0x0EA`–`0x134` on the 2560.
6. At the next reset tfw-boot verifies the confirm request's signature (#231),
   advances the floor to the image's version and settles `GOOD`.

## Arch classes

| Class | Parts | Layout | Receives over | Who verifies | Floor |
|---|---|---|---|---|---|
| AVR, no boot section | ATtiny85 | none: no secure boot, no OTA (proposed exemption) | — | nobody | none |
| AVR, 4 KB boot section | ATmega328P, ATmega32U4 | one internal slot; the staged image and a backup of the running one in an external SPI store | network and serial, in the application | the application gates; `tfw-boot` verifies, copies and evaluates | the element's monotonic counter |
| AVR, 8 KB boot section | ATmega2560 | A/B by swap-move; network images staged in an external SPI store | network and serial in the application; serial in `tfw-boot` too | as above, plus the manifest in the application | as above |
| Cortex-M33 under TF-M ([trust-model ADR](../cortex-m/adr-trust-model-vs-tf-m.md) (b1)) | STM32H5, nRF54L15, MCXN947, RP2350 | MCUboot's primary and secondary slots, written through PSA Firmware Update | the non-secure application, which forwards each command to our update partition | our update partition before the install; MCUboot (BL2) at every boot | MCUboot's per-image security counter |
| Cortex-M, `tfw-boot` port | an M33 under option (a); an M7 without an SoC root of trust | A/B: a hardware bank swap where the part has one, swap-move otherwise | the application | `tfw-boot` port | a counter in OTP or secure flash, per port ADR |
| Composed vendor boot | ESP32-P4 (ESP-IDF) | ESP-IDF's `ota_0`/`ota_1` and `otadata` | the application | ESP-IDF secure boot v2, plus our trailer v1 (`board_id` `0x80`) | layer 0's record in the `tfw_floor` partition, raised by layer 0 at a verified confirm ([below](#where-the-anti-rollback-floor-lives)); the application reads the eFuse secure version only on a partition table without `tfw_floor`, which the board's own table has |
| Platform image | i.MX 95 M7 | pending #15 | pending #15 | AHAB and the ELE | pending #15: the AHAB fuse version is per container set |

**AVR stages outside the MCU.** On classic AVR only boot-section code can
execute `SPM`, and an entry point the application could call would void the
BLB1 read barrier that keeps the UDS out of its reach. The W5x00 session does
not fit either boot section: it is about 2 KB, and the 2560 is over by 660 to
1 230 bytes, the 328P by more than 4 KB. So the application receives the image,
over Ethernet or serial, and streams it into an SPI store on the shield bus.
`tfw-boot` takes it from the store at the next reset. The boot never parses
network input.

**What each AVR image carries.**

| Board | Boot | Application | Transports in the shipped image |
|---|---|---|---|
| ATmega2560 | serial session, swap-move, trial; or store read, swap-move, trial, with the confirm request. Each fits the 8 192-byte boot section; both together do not ("The 2560 with OTA and the store", below). `make bootloader-check` prints each row's size | `ETH=1`, stager, manifest reader: 29 522 of 65 536 with `CRYPTO=atecc608a`, 39 790 with the default `auto` | both |
| ATmega328P | verify only, the base row. The store row `atmega328p:atecc608a:atecc608a:atecc608a:0:1`, without the `PREV` restore (option (a), below), overflows the 4 096-byte boot section (the part's largest `BOOTSZ`) and is not in `BOOT_SUPPORTED`; OTA activation on the 328P is open work in #618. `make bootloader-check` prints the sizes | `ETH=1`, stager: 23 072 (W5100). No manifest reader: `mk/firmware.mk` refuses `OTA_MANIFEST=1` on this board | both, under the 28 672 region budget (`FLASH_BUDGET` in `boards/atmega328p/profile.mk`) |
| ATmega32U4 | verify only, the base row: 3 700 of 4 096; the store row with the restore, `atmega32u4:atecc608a:atecc608a:atecc608a:0:1`, is a candidate, 1 710 bytes over the section (`make bootloader-candidate BOOT_CANDIDATE=atmega32u4:atecc608a:atecc608a:atecc608a:0:1`, below) | the controller is wired in the build (`ETH_CHIP ?= w5100` in the 32U4 profile); with the stager 18 626 of 14 336, 4 290 over, so no image ships it | follow-up |

### Slot layout per board class

From each board's `profile.mk` (`FLASH_TOTAL`, `FLASH_BUDGET`), the boot
rows in `mk/boot.mk` (`BOOT_SUPPORTED`) and ADR decision 7.

| Board | Flash | Layout | State on main |
|---|---|---|---|
| ATtiny85 | 8 KB, no boot section | none: no secure boot, so no verified update | the one board without OTA (ADR open question 3) |
| ATmega328P | 32 KB, 4 KB boot, 28 672 B application budget (the region below tfw-boot; the element tier builds `ETH=1` within it) | one internal slot; no boot-time rollback (option (a), [below](#the-328p-and-32u4-fallback-from-prev-52)): a failed trial ends in recovery and needs a reflash | the store row, without the `PREV` restore, is not in `BOOT_SUPPORTED`: it overflows its 4096-byte boot section (`make bootloader-candidate`, [below](#the-328p-and-32u4-fallback-from-prev-52)) |
| ATmega2560 | 256 KB, 8 KB boot | A/B by swap-move: 64 KB slots (`TFW_SWAP_SLOT_LEN`), primary at `0x00000`, secondary at `0x10100` (`TFW_SWAP_SECONDARY_BASE`), progress journalled at EEPROM `0x0E0`–`0x0E9` (`TFW_SWAP_RECORD_ADDR`) | runs on the `BOOT_OTA=1` and `BOOT_STORE=1` rows ([below](#atmega2560-ab-by-swap-move)) |
| ATmega32U4 | 32 KB, 4 KB boot, 14 336 B budget | as the 328P | written, not run: the `PREV` restore is not on a `BOOT_SUPPORTED` row (it overflows its 4 096-byte boot section); the W5100 is named in the build (`ETH_CHIP ?= w5100`); the `ETH=1` stager does not fit the 14 336-byte budget ([engineering.md](engineering.md#the-32u4-measured)) |
| ESP32-P4, esp32-qemu | 16 MB | ESP-IDF's `ota_0`/`ota_1`, `otadata` and app rollback, composed | runs (#48) |
| Cortex-M33 under TF-M | per part | MCUboot's primary and secondary, written through PSA Firmware Update, composed | the staging, install, trial and confirm session over PSA Firmware Update (`src/tz/ota_fwu_psa.c`) and `make tfm-ota-image` are written; the session runs on the host only (`test/unit/test_ota_fwu_psa.c`), and no image links it. The update partition and its non-secure client are not written ([plan 1692](../plans/1692.md)) |
| Cortex-M on tfw-boot (mps2-an505) | per part | A/B: the part's bank swap, swap-move otherwise; geometry is boot-HAL data | runs under QEMU (`sdk/go/cmd/tfwctl/ota_ab_qemu_test.go`, CI) |
| Cortex-M on tfw-boot (mps2-an500) | per part | the store row and the A/B row (`BOOT_SUPPORTED`); no `BOOT_OTA=1` row | rows in `BOOT_SUPPORTED` |
| STM32H573I-DK, NUCLEO-H563ZI, Pico 2 W, nRF54L15-DK and FRDM-MCXN947 on tfw-boot | per part | the base row only (`BOOT_SUPPORTED`): no store, no A/B, no OTA in boot | no OTA row |
| i.MX 95 M7 (frdm-imx95-m7) | 256 KiB ITCM | AHAB, pending #15 (ADR decision 12) | the install-time check of the trailer, the manifest and the floor is written (`src/core/ota_gate_imx95.c`) and runs on the host; no image stages an update or links it |

## Device state machine

### Slot states

Every class reports the same states through `OTA_INFO`. On AVR they are encoded
in the platform block's `boot_state` and `ota_state`, extended and never
renumbered (ADR). The bootloader owns the transitions marked
`boot`; the application owns the rest.

| State | Meaning | Left by |
|---|---|---|
| `EMPTY` | no image staged | `OTA_BEGIN` (app) → `RECEIVING` |
| `RECEIVING` | bytes arriving into the store or the inactive slot | `OTA_END` with every byte → `STAGED`; a new `OTA_BEGIN` restarts |
| `STAGED` | every byte arrived; nothing verified | the application's gate → `VERIFIED` or `FAILED` |
| `VERIFIED` | trailer, board id, floor, measurement, signature and, where verified, the manifest passed the gate | `OTA_ACTIVATE` → `PENDING` |
| `PENDING` | to be tried at the next reset | boot: copy or swap, evaluate → `TRIAL`, or roll back → `FAILED` |
| `TRIAL` | running once, not confirmed; the trial deadline and the watchdog are armed | `OTA_CONFIRM` writes a signed confirm request; at the next reset the boot verifies it → `CONFIRMED`; a reset without a valid request → boot rolls back → `FAILED` |
| `CONFIRMED` | confirmed by the control plane; the floor not yet advanced | boot, next reset: floor := version → `GOOD`; `OTA_BEGIN` is refused until then |
| `GOOD` | the image the device boots | replaced when another image confirms |
| `FAILED` | refused, or the trial ended unconfirmed; the failed measurement is not kept in the platform block | overwritten by the next `OTA_BEGIN` |

### ATmega2560: A/B by swap-move

```
application: EMPTY/FAILED ─OTA_BEGIN─► RECEIVING ─OTA_END─► STAGED ─gate─► VERIFIED
               (network: into the SPI store; serial: into the store, or the
                boot session writes the secondary slot directly)
             VERIFIED ─OTA_ACTIVATE─► PENDING ─reset─►
boot:        PENDING: verify the store copy, copy it into the secondary slot,
             swap-move (progress in EEPROM), evaluate the primary
               ─ok─► TRIAL, arm the watchdog ─jump─►
               ─refused─► swap back, FAILED, evaluate and boot the previous image
application: init OK, tfw_app_after_update OK ─► connect, attest, wait
             tfw_app_after_update refused ─► reset at once (a failed trial)
             init refused, or the descriptor failed its checks ─► reset at
             once (a failed trial; tfw_app_after_update is not asked)
             ─OTA_CONFIRM─► confirm request with its signature; the deadline
             still runs (deadline expired ─► reset, confirmed or not)
boot:        TRIAL at reset, valid request ─► CONFIRMED
             TRIAL at reset, no valid request ─► swap back, FAILED, flags: fell back
             CONFIRMED at reset ─► floor := version, GOOD, then anything PENDING
```

### ATmega32U4 store row (unsupported candidate) and the ATmega328P

The diagram is the 32U4 store row with the `PREV` restore,
`atmega32u4:atecc608a:atecc608a:atecc608a:0:1`. It is a candidate, not in
`BOOT_SUPPORTED` (`mk/boot.mk`): the supported 32U4 row has no store.

```
application: OTA_BEGIN ─► back the running image up to the store's PREV
             OTA_DATA… ─► the store's STAGE  ─OTA_END─► STAGED ─gate─► VERIFIED
             VERIFIED ─OTA_ACTIVATE─► PENDING ─reset─►
boot:        PENDING: copy STAGE into the application region (idempotent),
             TRIAL, evaluate the internal copy (authoritative)
               ─ok─► arm the watchdog ─jump─►
               ─refused─► copy PREV back, FAILED, flags: refused
application: as the 2560
boot:        TRIAL at reset ─► copy PREV back, FAILED, flags: fell back,
             evaluate PREV as every boot ─ok─► run it ─refused─► halt (programmer)
             CONFIRMED at reset ─► floor := version, GOOD
```

The ATmega328P has no rollback. Its profile sets `BOOT_PREV ?= 0` and
`OTA_NO_PREV := 1` (`boards/atmega328p/profile.mk`): the application backs
nothing up to `PREV`, and its store row drops the restore and the confirm.
Neither the 328P nor the 32U4 image links `OTA_CONFIRM` (the `OTACTL_SRCS`
selection in `mk/firmware.mk`). A failed 328P trial leaves no image to fall
back to: the part ends in recovery and needs a reflash. Its store row is not in
`BOOT_SUPPORTED` either.

- The bootloader evaluates the image it is about to boot, on every boot, in the
  same order: trailer, board id, floor, measurement, signature. That includes
  the restored or swapped-back fallback. The application's gate saves a reboot
  into a refusal; it is not a security boundary.
- **Authorization** (#137). `OTA_ACTIVATE` and `OTA_CONFIRM` carry a COSE_Sign1 ES256 signature
  by the row key ([api.md](api.md), "Authorization by the row key"), and
  tfw-boot checks it at the next reset, option (ii), with the verifier and key
  that check the image. The application writes the activate signature into the
  store beside the `MARK`, and the confirm signature into the confirm request
  in EEPROM (`TFW_BOOT_CONFIRM_ADDR`, `TFW_BOOT_CONFIRM_LEN` bytes). tfw-boot rebuilds the payload from the trailer and the
  floor; a `MARK` whose signature fails is cleared and reported `FAILED`, as a
  refused image is, and a confirm request whose signature fails is no confirm,
  so the trial rolls back. `OTA_CONFIRM` stores the signature `OTA_AUTH` held in
the 75-byte confirm request (`src/core/ota_ctl.c`, #231), and tfw-boot settles
the request only when its magic, CRC and measurement match and that signature
verifies over the Sig_structure it rebuilds from the primary's trailer, with
the image path's key and verifier (`boot/boot_swap.c`, `confirm_requested`).
- **The confirm keeps the trial deadline.** An
  application that cannot verify the confirm signature itself must not end the
  trial on it: `OTA_AUTH` takes any 64 bytes, so a confirm that stopped the
  deadline would let an unauthenticated client keep an unattested image running
  for ever. Under option (ii) no row's application verifies (the element tier's
  verify is tfw-boot's call into the element too), so on every row `OTA_CONFIRM`
  writes the confirm request and does **not** stop the deadline; the confirm
  handler calls no trial function (`src/core/ota_ctl.c`), and
  `src/core/ota_trial.c` has none that stops the deadline. `tfw_ota_trial_poll` goes on as in any trial: it pets the watchdog
  until the deadline and then stops, and the watchdog resets into tfw-boot
  within one 8 s period. The trial therefore ends in a reset either way, the
  deadline's or an earlier `RESET` from the control plane, and that boot
  verifies the recorded confirmation: valid, the image is `CONFIRMED` and
  settles to `GOOD`; invalid or absent, it falls back as an unconfirmed trial.
  A row whose application verified the signature before recording it could stop
  the deadline at the confirm; no row does.
- Option (i), the application verifying at the
  command, is rejected: the soft provider has no application verifier
  (`src/crypto/soft/provider.c`, `tfw_crypto_verify_image` returns
  `TFW_ERR_UNSUPPORTED`), linking micro-ecc into the application
  costs kilobytes on the 4 KB parts, and a confirm verify at UECC_OPT 0 cannot
  finish inside the 60 s trial deadline (`TFW_OTA_TRIAL_TIMEOUT_S`). The cost of
  (ii), all estimates, not measured:

  | Row | Boot flash | Fits | Time at the settling boot |
  |---|---|---|---|
  | 2560 soft base (UECC_OPT 0) | about 250 B: the Sig_structure prefix, the payload encoding, one SHA-256 and verify call, the signature read | no: the supported soft row, which links no OTA, is 8 164 / 8 192 (`make bootloader`, avr-gcc 14.2.0), 28 B free | one more P-256 verify, about 303 s more, so about 606 s at the activation boot and 303 s more at the confirm-settling boot; every other boot unchanged |
  | 2560 element tier | about 200 B; the verify is the element's | 8192 B: not on the serial row (`BOOT_OTA=1`), 8 138 B, 54 B free; yes on the store row (`BOOT_STORE=1`), 7 056 B ([secure-boot/cli.md](../secure-boot/cli.md#make-boot-flash--write-tfw-boot-to-the-board)) | tens of ms |
  | 328P and 32U4, 4 KB boot (trailer-only) | about 250 B | not established; the 328P has no soft row | as the 2560 at the same UECC_OPT |
- **One trial.** The trial state is written before the jump, so any reset in
  it, whether the deadline, the watchdog, a crash or a power cut, rolls back.
  There is no attempt counter. The same image is not activated again: at a
  fallback, before the fallback itself, `tfw-boot` clears the store's `MARK`
  (`tfw_boot_stage_forget`,
  `boot/boot_stage.c`), so no later reset copies the failed image back in. The
  clear programs the `MARK`'s magic to zero, so a clear a reset cuts short
  leaves no `MARK` either.
- **The timeout** is per board, `TFW_OTA_TRIAL_TIMEOUT_S` in
  `boards/*/board_profile.h`, 60 s on each AVR board with a boot section
  (ADR, "Where the timeout is configured"). The application
  counts it; `tfw-boot` arms the watchdog, which the application SDK pets during
  the trial.
- **The floor advances after confirm**, at the next reset and before any pending
  image is handled. Advancing it on the trial boot would put the fallback below
  the floor, and it would be refused.
- **After a rollback**, the restored image is the full previous application,
  network and stager included, so the next round starts exactly as the first.
  It reports `FAILED` and the fallback flags in `OTA_INFO`; the failed
  measurement is not kept. It reports its old `FWHash` at attestation.

### The trial state machine (#77)

The transitions are pure functions in `boot/boot_trial.{c,h}`, over the two
state bytes of the platform block; a transition in the wrong state answers
`TFW_ERR_BAD_STATE` (19) and changes nothing. Host tests drive every
transition and every refusal (`test/unit/boot/test_boot_trial.c`). The
encoding, from `include/tfw/boot.h`:

| Byte | Values |
|---|---|
| `boot_state` | `EMPTY` 0, `STAGED` 1, `GOOD` 2, `TRIAL` 3, `CONFIRMED` 4 |
| `ota_state` | `IDLE` 0, `RECEIVING` 1, `VERIFIED` 2, `FAILED` 3, `PENDING` 4 |

| Function | Transition | Refused (`TFW_ERR_BAD_STATE`) |
|---|---|---|
| `tfw_boot_trial_at_reset` | picks, in order: `TRIAL` → fail, `CONFIRMED` → settle, `PENDING` → try, else boot; on the 2560, `TRIAL` with a valid confirm request (ADR decision 8) → confirm, then settle | never |
| `tfw_boot_trial_arm` | `PENDING` → `TRIAL`, before the jump | nothing pending; a trial running; a confirm not yet settled |
| `tfw_boot_trial_fail` | `TRIAL` or `PENDING` → `TRIAL`, `FAILED`, so every later reset fails again; a pending image refused at evaluation never boots, even once a transient failure clears | no trial and nothing pending |
| `tfw_boot_trial_confirm` | `TRIAL` → `CONFIRMED`, called only by tfw-boot at reset, from `OTA_CONFIRM`'s request record | outside a trial; a trial already failed |
| `tfw_boot_trial_settle` | `CONFIRMED` → `GOOD`, floor := version | no confirm |
| `tfw_boot_trial_activate` | `VERIFIED` → `PENDING`; reached only from the host tests: the wire's `OTA_ACTIVATE` re-verifies the image and writes the store's MARK instead (`src/core/ota_activate.c`) | no verified image; a trial running; the measurement given as the last failed one |
| `tfw_boot_trial_begin_permit` | — | `OTA_BEGIN` while an image is pending; while a confirm is not yet settled |

On a single-slot board the boot session (`recovery_ota.c`) writes the
application region directly. On it:

- `STAGED` is stored before the first page is erased. A transfer that stops,
  even after the last page, leaves `STAGED`, and `tfw-boot` refuses to boot it.
- A verified `OTA_END` is `PENDING` at once and armed in the same write:
  `STAGED` → `TRIAL`. The floor does not move.
- A reset that finds `TRIAL` writes `FAILED` and stays in recovery. There is
  no previous image to restore, so recovery is another OTA round, which
  `OTA_BEGIN` accepts.
- A reset that finds `CONFIRMED` evaluates the image, advances the floor to its
  version and writes `GOOD`, before the update request is served. `GOOD` waits
  for the authority to hold the floor: an element that refuses the counter
  write leaves `CONFIRMED`, the image boots without an update session, and the
  next reset retries the advance.
- Every reset reads the floor from its authority before anything is evaluated,
  except a `TRIAL` failed at reset, which evaluates nothing. Where there is no
  element the authority is the EEPROM copy. An element that is there and fails
  the read is not covered by that copy: nothing is verified and nothing runs,
  the boot lands in recovery with `TFW_ERR_CRYPTO`, every image an update
  delivers is refused with the same status while the read fails, and the block
  is not written -- a `CONFIRMED` is settled at the first reset that reads the
  counter. `RESET` from recovery reads it again.
- Recovery refuses `OTA_BEGIN` with `TFW_ERR_BAD_STATE` while the block is
  `CONFIRMED`. The first page would replace `CONFIRMED` with `STAGED`, and the
  confirmed version's floor advance would be lost: an older signed image could
  then be accepted once the counter read recovered. The refusal writes nothing,
  so a reset leaves `CONFIRMED` and settles it; a transfer is accepted once that
  settle has written `GOOD`. The way forward is a reset (`RESET` from recovery),
  not a retried transfer.

What a reset in the middle of each write leaves:

| Write | Reset before it | Reset during it | Reset after it |
|---|---|---|---|
| `STAGED`, before the first page | the old state, region untouched | a torn block | `STAGED`: recovery |
| `TRIAL`, after a verified `OTA_END` or a pending image at reset | `STAGED` or `PENDING`: recovery, or tried again | a torn block | `TRIAL`: the next reset fails it |
| `FAILED`, a trial found at reset | `TRIAL`: failed again | a torn block | `FAILED`: recovery |
| settle, element tier: counter, then `GOOD` | `CONFIRMED`: settled again | the counter is the element's, carried on from where it stopped; the block is torn | between the two, `CONFIRMED` with the counter advanced: the advance is no step, only `GOOD` is written; a refused counter write writes nothing: `CONFIRMED`, settled again; a refused counter read writes nothing either: recovery, `CONFIRMED`, where `OTA_BEGIN` is refused until a reset settles it |
| settle, software tier: floor and `GOOD` in one block | `CONFIRMED`: settled again | a torn block | `GOOD` |

A torn block fails its CRC, and the next reset finds no usable platform block:
recovery, with no pinned key, so nothing verifies until a programmer rewrites
the region. Recovery never writes the zeroed block it was given over the torn
one. The store `MARK` is cleared at fallback, so the failed
image is never copied back in, and the failed measurement is not kept in the
platform block.

### When rollback happens

ADR decision 9; the trial state machine above.

- A reset in `TRIAL` without a confirm request whose signature verifies: the
  watchdog, the per-board deadline, a crash, or a power cut.
- `init` fails, or `tfw_app_after_update` refuses, during the trial. Either
  ends the trial at once by the same reset.
- An image refused after the swap: board id, signature or floor.

A rolled-back image is never copied back in, and its `MARK` is cleared.
Recovery is another OTA round. An activation signed for another measurement, or
an image below the floor, is not taken, so nothing rolls back.

### Where the anti-rollback floor lives

ADR decision 5. It advances only at settle, never on a trial boot.

| Tier | Counter |
|---|---|
| AVR element (ATECC608C), every shipped AVR board | the element's monotonic counter 0, `TFW_ATECC_COUNTER_BOOT` |
| AVR soft | `rollback_floor`, 4 bytes at platform-block offset 40 (`0x028`–`0x02B`, `TFW_BOOT_EE_O_ROLLBACK_FLOOR`), inside tfw-boot's `[0x000, 0x140)` ([../secure-boot/api.md](../secure-boot/api.md#reserved-eeprom)); it holds against a replayed image, not against code on the device |
| ESP32 (ESP32-P4 board, QEMU) | layer 0's software floor: a two-copy record in the `tfw_floor` partition, read by layer 0 and the application (`boot/hal/esp32/l0_floor.c`, `src/hal/esp32/hal_ota.c`), written only by layer 0 after it verifies a confirm (`boot/hal/esp32/l0_floor_store.c`, `boot/hal/esp32/boot_l0.c`); it holds against a remote downgrade, not against someone who can write the flash ([user.md](user.md#the-esp32-floor)). ESP-IDF's eFuse anti-rollback runs on the esp32c3 QEMU machine only (`ESP_ANTI_ROLLBACK_TARGETS`, `boards/esp32-qemu/profile.mk`), where `TFW_L0_FUSE_FLOOR` holds the fuse against the image's `secure_version` and the record against its `image_version` (`mk/arch/esp32-targets.mk`); the flag is off on every other target and both boards |
| Cortex-M33 under TF-M | MCUboot's security counter in TF-M's non-volatile counters, which BL2 alone reads and raises; the update partition refuses an image below the last confirmed one's number before the install ([plan 1692](../plans/1692.md#the-floor-and-the-report)) |

No new EEPROM byte is needed. Every OTA record (`boot_state` at offset 48, the
swap journal, the confirm request) is already inside `[0x000, 0x140)`
(`TFW_BOOT_EE_LEN`, #125), and `0x135`–`0x13F` is spare.

### The manifest gate (#78)

The application, never `tfw-boot`, reads the SUIT envelope and refuses to
activate an image whose manifest does not hold. `src/core/suit.{c,h}` is the
reader and the gate; `tfw-boot` is unchanged. The reader is iterative, bounds
every length by what remains and by the profile, and refuses any member the
profile does not list:

```
107({2: bstr .cbor [bstr .cbor [-16, bstr32],
                    bstr .cbor 18([h'A10126', {} / {4: bstr<=32}, nil, bstr64])],
     3: bstr .cbor {1: 1, 2: seq, 3: bstr .cbor {2: [[1..4 bstr<=16]],
                                                  4: bstr .cbor [20, {1: vendor-id,
                                                                      2: class-id,
                                                                      3: bstr .cbor [-16, bstr32],
                                                                      14: image-size}]}}})
```

It authenticates before it parses: the manifest digest over the bstr-wrapped
manifest, then ES256 over the Sig_structure
`["Signature1", h'A10126', h'', payload]`, verified by the element
against the board id's one image key in slot 2, the key `tfw-boot` already
uses (`tfw_crypto_verify_image`). The gate writes
`VERIFIED` when every check holds and `FAILED` otherwise. `OTA_ACTIVATE`
runs the same checks again (`tfw_ota_manifest`, `src/core/ota_activate.c`)
before it writes anything, so a refused manifest writes no `MARK` and no boot
request.

**The signed payload** is the contents of the authentication wrapper's first
bstr: the CBOR encoding of the SUIT_Digest array `[-16, bstr32]`
(draft-ietf-suit-manifest-38 §5.2, §8.3). The Sig_structure's own byte-string
head is the only one around it, and the COSE object carries `nil` in its place.
A signature over the array wrapped once more is refused
(`test/unit/test_suit.c`: `test_a_signature_over_the_digest_array_reads`,
`test_a_signature_over_a_wrapped_digest_array_is_refused`). `tools/suit-emit/`
emits the same bytes (`test/unit/test_suit_emit.c`:
`test_the_tbs_is_the_vectors`,
`test_the_signed_payload_is_the_envelopes_digest_array`).

**The signature class** says how many blocks the wrapper holds. It is a file,
and an image links exactly one:

| Class | File | Wrapper after the digest | `TFW_SUIT_PQ_ALG` | Longest envelope (`TFW_SUIT_ENVELOPE_MAX`) |
|---|---|---|---|---|
| classical | `src/core/suit_sig_classical.c` | the ES256 block | 0 | 320 bytes |
| hybrid | `src/core/suit_sig_hybrid.c` | the ES256 block, then one block of `TFW_SUIT_PQ_ALG` | the COSE algorithm, such as -46 (HSS/LMS) | 2176 bytes |

Every image with the reader links the classical class. The hybrid class is
built and tested on the host; no board selects it yet, and no provider answers
its second check.

A hybrid board requires both blocks, over the one digest: ES256 under the same
image key, and the second under the board's post-quantum image key
(`tfw_crypto_verify_image_pq`), over a Sig_structure whose protected header
names that algorithm. The first block alone, the second alone, the two the
other way round, a third, and the same algorithm twice are refused with
`TFW_ERR_UNSUPPORTED`; either signature wrong is `TFW_ERR_CRYPTO`
(`test/unit/test_suit_hybrid.c`). A second block sent to a classical board is
an extra member and is refused like any other
(`test/unit/test_suit.c`: `test_a_second_block_is_refused_on_a_classical_board`).

`TFW_SUIT_ENVELOPE_LIMIT` is that 2176. `src/core/suit_sig_hybrid.c` counts the
longest envelope from its encoding and does not compile when a board's
`TFW_SUIT_PQ_SIG_MAX` makes it longer than the limit.

**An unsupported command, condition or parameter is refused**, never skipped
(§6.1), whether the draft defines it or not and whether
`suit-parameter-soft-failure` is set or not. That holds in the shared sequence,
in the `suit-install` of an integrated payload, and for a sequence the profile
does not have, such as `suit-validate`
(`test/unit/test_suit.c`: `test_an_unsupported_command_in_the_shared_sequence_is_refused`,
`test_an_unsupported_parameter_in_the_shared_sequence_is_refused`,
`test_a_command_sequence_the_image_profile_lacks_is_refused`;
`test/unit/test_suit_integrated.c`: `test_an_unsupported_command_in_install_is_refused`,
`test_an_unsupported_parameter_in_install_is_refused`,
`test_a_validate_sequence_is_refused`).

Existing status codes only:

| Refused | Status |
|---|---|
| truncated; a length past what remains or past its bound; an 8-byte argument; an envelope over `TFW_SUIT_ENVELOPE_MAX` | `TFW_ERR_RANGE` (11) |
| a wrong type, tag, key or algorithm; an unlisted or extra member; trailing bytes; an indefinite length | `TFW_ERR_UNSUPPORTED` (7) |
| the manifest digest or a signature | `TFW_ERR_CRYPTO` (14) |
| the vendor id, the class id against the board id, an unbound class id, the trailer's `board_id` | `TFW_ERR_UNSUPPORTED` |
| the image digest against the staged image or the trailer's measurement | `TFW_ERR_CRYPTO` |
| the size against the staged length or the trailer's `image_len` | `TFW_ERR_RANGE` |
| the sequence number against the trailer's `image_version`, or below the platform's rollback floor | `TFW_ERR_PROTECTED_REGION` (16) |

The vendor id is UUIDv5(URL, `https://github.com/jeremyhahn/trusted-firmware`)
in `include/tfw/config.h`; each class id is UUIDv5(vendor, board name) in the
board's `board_profile.h`. The build emits the bytes to sign: `make suit-tbs
IMAGE_VERSION=<n>` writes `.suit-manifest` and `.suit-tbs` beside the image,
and `make suit-envelope SUIT_SIG=<r||s>` wraps go-xkms's signature. For a
hybrid board `suit-tbs` also writes `.suit-tbs-pq`, the Sig_structure of the
second block: the same payload under the protected header of the board's
algorithm. `suit-envelope` takes that signature as `SUIT_SIG_PQ=<file>` and
writes the ES256 block, then the board's. `tools/suit-emit/` is built per board
and knows the class, so the two rules are the same for every board
(`scripts/test_suit_mk.py`). No signing code is in this tree. The vectors are
literals in `testdata/suit_vectors.h`,
and the hybrid ones in `testdata/suit_hybrid_vectors.h`.

Of the AVR boards only the ATmega2560 links the reader (`OTA_MANIFEST := 1` in
its `profile.mk`), on the element and auto tiers: `mk/firmware.mk` adds
`src/core/suit.c` and the classical class to the object list for `CRYPTO=atecc608a` or `auto`. The 328P and 32U4 keep the trailer alone (`mk/firmware.mk` refuses `OTA_MANIFEST=1` on them),
and the software tier has no stored key to verify against.

On AVR the application calls the gate at `OTA_ACTIVATE`
(`src/core/ota_activate.c`, through `tfw_ota_manifest` in
`src/core/ota_manifest.c`), after the state checks and before the
authorization or the `MARK` is written, so a refused manifest leaves the store
as `OTA_END` left it (the split gate, the ADR's decision 3: in `tfw-boot` the
check does not fit the 4 KB parts). `tfw-boot` keeps the P-256 verify over the image and the
trailer on every row. A board that does not link the reader links
`src/core/ota_manifest_none.c`, which answers `TFW_OK`, so `--gc-sections`
drops the gate and its image does not grow. The ESP32's layer 0 calls the same
gate, after the trailer, at the trial boot (`boot/hal/esp32/l0_gate.c`).

Carriage: the
stream carries the envelope after the image, in the padding before the
trailer, as a little-endian u16 length then the envelope, and `OTA_BEGIN`'s
total counts it. Erased padding reads as length 0xFFFF and is refused with
`TFW_ERR_RANGE`, as is a length of zero or one past the padding. `make
image-seal` writes it there from `make suit-envelope`'s `.suit` on a board that
checks, and refuses to run without one; the region `tfw-boot` reads is
unchanged. No new command id.

### The application stager (#75)

An image with an external store links `src/core/ota_stage.c` and the store's
driver, `src/store/spi_nor.c`. It answers the four session commands tfw-boot
answers, with the same payloads, states and refusals, and puts the bytes in
the store's `STAGE` area instead of application flash. The build selects it
by object list. `OTA_STAGE` defaults to `ETH` on a board whose `profile.mk`
names an `OTA_STORE`. The 328P, 32U4 and 2560 name `spi_nor`. An image built without
`ETH=1` builds without the stager unless `OTA_STAGE=1`.

- `OTA_BEGIN` checks the length first: it must exceed the trailer, fit
  `STAGE`, and be whole 256-byte pages. Then it erases the `MARK` sector, so a
  record from an earlier round is gone before a byte of `STAGE` changes.
- `OTA_DATA` takes the next offset only and erases each sector as the stream
  enters it.
- `OTA_END` needs every byte. It reads the trailer and checks the magic,
  version, board id and image length, then hashes the body and compares the
  hash with the trailer's measurement. A mismatch is `ERR_CRYPTO` and the
  session is `FAILED`. A match writes nothing: `OTA_END` checks the image,
  and `OTA_ACTIVATE` reads it back, checks it again and writes the `MARK`
  record (`tfw_stage_activate` in `src/core/ota_stage.c`),
  `[magic 'TFSG'][total_len:4][measurement:32]`, with the magic programmed
  last, so a record cut short by a reset reads as no record.
- These are the stager's checks only. Signature and version floor are
  tfw-boot's gate, which reads `MARK` and verifies `STAGE` again before it
  copies anything. On a board that links the reader, `OTA_ACTIVATE` checks the
  manifest first, its sequence against the floor included (above), and a
  refusal there writes nothing. The store is outside the trust boundary.

The chip select is D8 on every AVR board (ADR, open question 2, decided). It
is a single line in each `board_profile.h` (`TFW_OTA_STORE_CS_IO`). An
image that links the stager reserves the pin, as an Ethernet image reserves
the shield's.

`tfwsim` links the stager with `test/model/spi_nor_model.c`, a software
25-series part, as the store. `make test` runs the stager against the model.
The SDK's `StageImage` stages over serial and TCP in
`sdk/go/cmd/tfwctl/e2e_ota_test.go`.

### tfw-boot's copy of STAGE (#75)

A tfw-boot built with `BOOT_STORE=1` links `boot/boot_stage.c` and the store's
read-only bus, `boot/hal/avr/boot_ota_store_avr.c`. `main()` calls
`tfw_boot_stage_take` once per reset, after the platform block settles and
before a session or the `STAGED` check. The contract is in `boot/boot_stage.h`.

- **The mark.** The stager's `MARK` record names the staged stream. With no
  valid record, or a length that does not fit `STAGE` or the application
  region, nothing is copied and the boot goes on as before.
- **The re-check.** The staged trailer must parse, be bound to this board
  (`tfw_boot_binding_permit`) and not be below the floor
  (`tfw_boot_rollback_permit`). These are the same checks the gate makes. The
  SHA-256 over `image_len` staged bytes, through `tfw_boot_measure_from` on
  the build's own hash backend, must equal both the trailer's measurement and
  the mark's. The signature is not checked here: `tfw_boot_evaluate` checks
  it on the copied image, as on any other.
- **The copy.** Page by page through `tfw_boot_flash_write_page`. The body's
  pages go first; the page holding the trailer is written last. Until that
  page is written the region has no trailer for the new image, so a cut
  anywhere earlier leaves nothing that parses as it. On the 2560, `STAGE`
  (64 KB) is smaller than the region, so the trailer lands at the region's
  end, past the end of `STAGE`.
- **The hand-over.** `STAGED` is written before the first page. `GOOD` with
  `ota_state` `PENDING` is written after the last, so the image goes to the
  one trial boot (#82, `boot/boot_trial.c`, above) exactly as a session's
  verified `OTA_END` does. A fresh image is taken only where
  `tfw_boot_trial_begin_permit` allows a new round. An image that is already
  installed (its trailer equals the staged one) is not copied again.
- **An interrupted copy.** A reset mid-copy leaves `STAGED`. The next boot
  copies again from the first page: the store is never written by the boot, so
  the source is still there. This is resumed whatever the trial state is.

`test/unit/boot/test_boot_stage.c` runs this against the NOR model on the
mock's store bus, twice: under the 328P's profile, and as
`test_boot_stage_2560`, which includes an image that ends exactly at `STAGE`'s
end. The tests cover a valid copy into its trial; a bad hash, a wrong board
id, a missing mark and a version below the floor, each of which copies
nothing; and a copy cut at a chosen page that recovers on the next boot.

**`BOOT_STORE`** (`mk/boot.mk`) is its own setting and defaults to off, like
`BOOT_OTA`. The board's `OTA_STORE` says only that the part is fitted. Off,
`boot/boot_stage_none.c` is linked instead, and LTO folds its one call away.
It is the sixth field of a `BOOT_SUPPORTED` row
([engineering.md](../secure-boot/engineering.md)). Of the AVR boards only the 2560
without OTA in boot has it on, with swap-move; the MPS2
boards have store rows too. The 328P and 32U4 do
not: their 4 096-byte sections leave less room than the copy path costs
(`make bootloader-check` prints the sizes).

**The 2560's swap-move** (`boot/boot_swap.c`). The application region is the
primary slot: 64 KB at `0x00000`, the trailer at `0xFF80`, and one 256-byte
move unit above it. The secondary is at `0x10100`. Both are board data in the
2560's `board_profile.h` (`TFW_SWAP_*`, open question 7). There is no backup
area, because the other slot holds the fallback. The staged image is copied
into the secondary (`TFW_OTA_STAGE_DEST`), and the primary is untouched until
the swap. The move shifts the primary up a unit, top first. Then each unit
swaps in two writes, and each write's source survives the step after it.

Progress is journalled in two five-byte copies at EEPROM `0x0E0`–`0x0E9`.
Each copy holds the phase, the step, a sequence number and
a CRC-16 over the three. The phase also says which way the swap runs and, once
a forward swap ends, that the slots are swapped. Every advance writes the copy
not holding the current position, reads both back and checks that the new one
is now the newest valid copy. A reset that tears an EEPROM byte can leave a
value that is neither the old one nor the new one. That copy then fails its
CRC, and the other still names the step before, which the next boot resumes
from. If neither copy is valid, the position cannot be read, and the record
reads idle: nothing is moved on a guess. The gate judges the primary as it
stands, and a half-moved primary is refused into recovery, where a new image
swaps in whole.

The journal (`0x0E0`–`0x0E9`) and the confirm request (`0x0EA`–`0x134`) lie
inside tfw-boot's EEPROM, which ends at the wire's `EEPROMReservedEnd`
(`0x140`) on every board (#125). The firmware refuses host writes there:
`EEPROM_WRITE` answers `TFW_ERR_PROTECTED_REGION`, and `EEPROM_READ` takes the
same auth gate as the platform block (`src/caps/storage.c`).

`main()` makes three calls around the trial. Each changes nothing on a board
without the slots, where `boot_swap_none.c` is linked.

- **At reset:** a swap that a reset cut short is finished before anything
  reads a slot. If the slots are swapped:
  - a trial that ended unconfirmed falls back to the image before it, not to
    recovery;
  - a confirmed trial is kept, and the record goes idle before `GOOD` is
    written.
- **Before the gate:** a pending image is checked in the secondary first, by
  `tfw_boot_evaluate_at` at the secondary's base: the same trailer, board id,
  floor, measurement and signature checks as the primary's gate, with no
  second parser or hash. A refused image is never swapped: the block goes
  `GOOD` with `FAILED`, and the primary keeps running. A verified one is
  swapped into the primary, where `tfw_boot_evaluate` checks it again.
- **Refused, or on a failed trial:** the block is written first, `GOOD` with
  `FAILED` (`tfw_boot_trial_fall_back`, under fail's guard). Then the slots
  swap back. A reset between the two finds the block `GOOD` and the slots
  swapped, and runs the swap back then.

The serial session in the boot writes the secondary too, from
`TFW_OTA_STAGE_DEST`, so the primary is untouched while an image arrives. At a
whole `OTA_END`, `tfw_boot_swap_commit` stores `PENDING` with the primary's
image still `GOOD`, which is the state the store's copy leaves. It then checks
the image in the secondary, swaps it in, and `tfw_boot_evaluate` checks it
where it runs:

- **Refused in the secondary:** no swap page is written, the block goes
  `GOOD` with `FAILED`, and the primary boots.
- **Verified:** the trial is armed, as before.
- **Refused after the swap:** the slots swap back, and the previous image
  boots.
- **Reset from the commit on:** the next boot follows `main()`'s path. The
  image is checked again or the swap resumes, and the image goes to its one
  trial.

On a board with the slots the session does not store `STAGED`: the primary is
whole while an image arrives, so a reset during a transfer is an ordinary boot
through the primary's gate, not recovery. Recovery stays for a primary that
fails its gate. `write_page` stores `STAGED` only where `TFW_OTA_STAGE_DEST` is
the primary's base.

`mk/boot.mk` links `boot_swap.c` where the board has the slots (`BOOT_AB` in
`profile.mk`) and an image can land in the secondary. On the 2560 that is the
`BOOT_OTA=1` row and the `BOOT_STORE=1` row. Every other row and board links
the stub, whose commit does nothing, so a single-slot session writes in place
as before.

`test/unit/boot/test_boot_swap.c` (2560 profile) covers:

- a full swap;
- a reset cut at each of its 1 536 page writes;
- a rollback, and a cut during it;
- images that fill the slot;
- a boot that resumes a swap cut in each phase;
- a confirmed trial that keeps the swap;
- a failed trial that swaps back;
- a fall-back cut short and finished at the next boot;
- an image the gate refuses after the swap;
- an image refused in the secondary, which writes no swap page;
- a session cut short, which leaves the secondary written, the primary
  untouched, and a reset that boots the primary;
- a session image that is checked, then swapped, then tried (the secondary's
  check sees only the session's 2 page writes; the total is 2 + 1 536);
- a session image refused in the secondary: the session's 2 page writes and
  no swap;
- a session whose swap is cut, then a boot that finishes the swap and enters
  the trial.

`make bootloader-check` prints both rows' sizes against the 8 192-byte
section. Building tfw-boot with `-mcall-prologues` (`mk/arch/avr.mk`) shrinks
every row, and the `BOOT_OTA=1` row needs it to keep a margin.
The secondary's check reuses the gate, so a signed update is verified twice:
once in the secondary and once in the primary.

#### Limits and open items

- **The selects.** The store's select is D8 on every AVR board. The W5x00's
  (D10) and the SD socket's (D4) are held high while the boot has the bus
  open. Each is one `*_CS_IO` line in `board_profile.h`.
- **A stale mark after a UART update.** The boot never writes the store, so a
  mark stays until the application's next `OTA_BEGIN` erases it. An image
  installed over the boot's own session with an older image still marked
  would have that image copied back over it, unless the floor refuses it. No
  row has both a boot session and a store: the `BOOT_OTA=1` row has a session
  and no store, and the store row has no session in the boot, so nothing can
  do this. A future row with both takes a staged image only when the platform
  block says the application staged one (ADR).
- **The store on the 4 KB parts.** It does not fit next to the element tier.
  Options:
  - The application copies before the reset. Code outside the boot section
    cannot program flash on AVR, so this needs a small page-write entry point
    in the boot section. The boot still evaluates the copied image at the next
    reset.
  - The store only on the 2560.
  - A smaller signature tier. There is none below the element path these rows
    already use.
- **The 2560 with OTA and the store.** It does not fit, so it is not a row:
  `make bootloader` refuses this configuration before it builds. Built with
  `ARCH_BOOT_OPT_CFLAGS` (`-mcall-prologues -mstrict-X
  -fno-tree-scev-cprop`), the element tier is 9 788 bytes, 1 596 over the
  8 192-byte section, and the soft tier (`soft`, `soft`, `ed25519-donna`; not a
  row, since the verifier is P-256 on every row) tens of kilobytes over. What
  is left without a change of behaviour is worth tens of bytes, not hundreds.

  Each image takes one update path (question 6, decided), as the
  application takes one transport, and the build says so by file selection:
  - `make bootloader` and `make boot-flash` refuse `BOOT_OTA=1 BOOT_STORE=1`
    at parse time (`mk/boot.mk`) with a message that names the two choices:
    `BOOT_OTA=1 BOOT_STORE=0`, OTA in tfw-boot, for an application built
    `OTA_STAGE=0`; or `BOOT_OTA=0 BOOT_STORE=1`, the external store, for an
    application built `OTA_STAGE=1`. `make bootloader-candidate` still
    measures the pair.
  - An application built `OTA_STAGE=1`, the Ethernet image's default, links
    `src/core/update_request_store.c` in place of `update_request.c`
    (`mk/firmware.mk`): it stages with `OTA_BEGIN`/`OTA_DATA`/`OTA_END` and
    answers `RESET(1)` with the existing `TFW_ERR_UNSUPPORTED`.
  - An application built `OTA_STAGE=0` links `update_request.c` and
    `ota_stage_none.c` and none of the store's files, so `RESET(1)` reaches
    the session and the store's commands answer `TFW_ERR_UNKNOWN_CMD`. It links
    `ota_ctl.c` and `ota_auth.c` as the stage image does, so `OTA_INFO`,
    `OTA_AUTH` and `OTA_CONFIRM` read and confirm the trial of an image the
    session installed.

  `scripts/test_boot_onepath.py` pins the refusal and both object lists;
  `tfwsim` (the stage image) and `tfwsim-otaboot` (the image without the
  stager) answer each other's commands through `tfwctl`
  (`sdk/go/cmd/tfwctl/e2e_onepath_test.go`). The defaults do not pair: the
  2560's default tfw-boot is the development-only soft row, which takes no
  update (`BOOT_OTA=0 BOOT_STORE=0`), and its default application is the
  stage image (`ETH ?= 1` makes `OTA_STAGE` 1). With `BOOT_TIER=atecc608a`,
  `BOOT_OTA` defaults to 1, which does not pair with that application
  either. Name the update path in both builds.

  **The store-copy boot and the trial.** What a `BOOT_STORE=1`
  boot does with a staged image. The tests are in
  `make boot-test`; the simavr suite runs this row too (below).
  - (a) Trial: yes. The copy leaves the image `PENDING` in the secondary
    (`boot/boot_stage.c`), the swap takes it in (`boot/boot_main.c`)
    and it is armed `TRIAL` before the jump (`boot/boot_main.c`,
    `boot/boot_trial.c`). Pinned by `test_boot_swap`:
    `test_a_store_image_unconfirmed_swaps_back_and_is_not_retried`, from the
    real copy out of the NOR model.
  - (b) Confirm: yes. Only `CONFIRMED` settles (`boot/boot_trial.c`).
    `OTA_CONFIRM` (`src/core/ota_ctl.c`) writes the signed confirm request,
    and tfw-boot calls `tfw_boot_trial_confirm` only when that request
    verifies (`confirm_requested`, `boot/boot_swap.c`). Pinned by
    `test_a_confirmed_store_image_settles_and_is_not_copied_again` and
    `test_a_signed_confirm_request_settles_the_trial`.
  - (c) Rollback: yes. A reset that finds `TRIAL` (`boot/boot_trial.c`)
    swaps back to the image before it (`boot/boot_swap.c`, from
    `boot/boot_main.c`). The store's mark, still present, does not
    re-copy the failed image (`boot/boot_stage.c`). An image refused after
    the swap swaps back the same way (`boot/boot_main.c`). Pinned by
    `test_a_store_image_unconfirmed_swaps_back_and_is_not_retried` and
    `test_an_image_refused_after_the_swap_swaps_back`.
  - (d) Anti-rollback floor: yes. The image is checked before any page is
    copied (`boot/boot_stage.c`), in the secondary before the swap
    (`boot/boot_swap.c`) and by the gate in the primary. The floor moves
    only at settle (`boot/boot_main.c`). Pinned by
    `test_an_image_below_the_floor_copies_nothing` (`test_boot_stage_2560`),
    `test_a_store_image_below_the_floor_never_reaches_a_slot`, and by
    `test_settle_advances_the_floor_to_the_confirmed_version`
    (`test_boot_trial`). The gate's own floor check is pinned by
    `test_boot_policy`, which does not depend on the row.

### The 328P and 32U4 fallback from PREV (#52)

Both halves run in host tests. Neither runs on a board, and the restore runs
under simavr only on demand, outside CI (below).

- **The backup, in the application.** An image that links the stager on a
  board without `BOOT_AB` also links `src/core/ota_prev.c` (`mk/firmware.mk`);
  the 2560 links `ota_prev_none.c`, since its other slot is the fallback, and
  so does the 328P, whose tfw-boot has no restore (`OTA_NO_PREV`, below).
  `OTA_BEGIN` erases `MARK`, then erases `PREV` and copies the application
  region into it through `tfw_hal_flash_read`, before any `OTA_DATA` is taken.
  `PREV` is laid out as the region itself, its trailer at the end.
  `test/unit/test_ota_stage.c` and `tfwsim` link the real backup; the
  slot-sized test counts `PREV`'s sector erases.
- **The restore, in tfw-boot.** A `BOOT_STORE=1` row without `BOOT_AB` and
  with `BOOT_PREV=1` (every such board but the 328P, below) links
  `boot/boot_prev.c` in place of `boot_swap_none.c` (`mk/boot.mk`). A `TRIAL`
  found at reset, and a pending image the gate refuses after the copy, both
  copy `PREV` back whole with the store's own copy loop
  (`tfw_boot_stage_copy`, trailer page last), then store `GOOD` with `FAILED`
  (`tfw_boot_trial_fall_back`). The block is written after the copy, so a reset
  mid-copy finds `TRIAL` or `PENDING` and copies again. `main()` evaluates the
  restored image as every boot; refused, it halts in `recovery_halt.c`, for the
  programmer. `test/unit/boot/test_boot_prev.c` (the host board's profile, which is the 328P's) covers a trial
  found at reset, a refused pending image, nothing to fall back from, a restore
  cut short and redone, and a store that does not answer.
- **Neither the 32U4's row nor the 328P's store row is a row.** The
  32U4's `BOOT_STORE=1` row is not in `BOOT_SUPPORTED`: with the restore it does not
  fit its 4 096-byte section, and the 328P store row with the restore dropped
  overflows it too, while the base rows fit (`make bootloader-candidate`
  prints each candidate's size or ld's overflow). BOOTSZ 4096 is already the largest setting on
  both parts, so there is nothing to raise. A row joins `BOOT_SUPPORTED` only
  once it fits and `bootloader-check` passes it; a candidate is measured on
  CI's image by `make bootloader-candidate BOOT_CANDIDATE=<row>`
  (`mk/boot.mk`), which builds the row without adding it and prints its size
  against the section, or ld's overflow. The 328P store row is therefore not in
  `BOOT_SUPPORTED`; OTA activation on the 328P is open work in #618. The 328P and 32U4 link `ota_trial_none.c` (below).
  `test/integration/simavr/boot_harness.c`'s `prev` row (an unconfirmed trial
  restores `PREV`; a refused pending image restores it; a corrupt `PREV`
  halts; each `GOOD`, `FAILED`) runs only by hand, as
  `make integration-test-boot-prev BOARD=atmega32u4`, outside
  `integration-test-boot` and CI. The target refuses the 328P, which has no
  `PREV` restore, and the 2560, which falls back to its secondary slot.
- **Option (a): the 328P keeps no restore.** The 328P tfw-boot keeps
  signature verification and activation and drops the `PREV` restore and
  confirm: no boot-time rollback on the 328P row, and a failed activation is
  recovered by reflash. Rollback stays on the 2560 and 32U4 rows where it
  fits. This is a row limit in `docs/SPEC.md`. No AVR row of tfw-boot links a manifest check
  (the manifest is checked by the application at `OTA_ACTIVATE`,
  `src/core/ota_manifest.c`), and both parts' applications already link
  `ota_manifest_none.c`, since only the 2560's `profile.mk` sets
  `OTA_MANIFEST`. What the store row adds to the boot is the store's copy
  (`boot_stage.c`), the activate authorization's Sig_structure and verify
  (`boot_cose.c`, `authorized()`) and the store's bus; the 328P row does not
  add `boot_prev.c`. Confirm is not on this row: `boot_prev.c`'s
  `tfw_boot_swap_at_reset` fails every `TRIAL` without reading a confirm
  request (only `boot_swap.c` reads one), and neither part's application links
  `OTA_CONFIRM`.
- **What the 328P store row links.** `boards/atmega328p/profile.mk` sets
  `BOOT_PREV ?= 0`, and the store row (`atmega328p:atecc608a:atecc608a:atecc608a:0:1`)
  links `boot_swap_none.c` in place of `boot_prev.c` (`mk/boot.mk`), with
  `boot_stage.c`, `boot_cose.c` and the store's bus unchanged. A `TRIAL` found
  at reset, and a pending image the gate refuses after the copy, have nothing
  to fall back to: `main()` ends the trial (`TRIAL` or `PENDING` to `FAILED`)
  and the part stops in `recovery_halt.c`; it is recovered by reflash. The row
  is not in `BOOT_SUPPORTED`: it measures 1 484 bytes over its 4096-byte boot
  section (above). The 32U4 and the single-slot MPS2 rows keep
  `boot_prev.c`, the 2560 its swap-move. The 328P application links
  `src/core/ota_prev_none.c` and does not back the running image up in
  `OTA_BEGIN` (#317): with no restore on this part tfw-boot never reads that
  backup, so `boards/atmega328p/profile.mk` sets `OTA_NO_PREV` and
  `mk/firmware.mk` selects the stub as it does for `BOOT_AB=1`.
On the 328P `OTA_STAGE=1` image this saved 164 bytes of flash (19826 to
19662) and left RAM unchanged at 1101 bytes when it landed, measured with avr-gcc by
`make firmware BOARD=atmega328p OTA_STAGE=1`, with the backup (`314d02980`)
and with the stub.

### The OTA round under simavr (#75, #77)

`make integration-test-boot` runs the real tfw-boot and the real application
image under simavr on three 2560 rows: `BOOT_OTA=1`,
`BOOT_STORE=1`, the store row (`boot_harness ... store`), and the soft base
row, which takes no update. On the store row the
NOR model (`test/model/spi_nor_model.c`) sits on the emulated SPI bus behind
D8, and the harness lays in it what the stager leaves: the signed image, padded
to pages, its trailer last, and the `MARK` record. The images are trailer v1
with the board id, signed by the harness's modelled element as every image in
that suite is. The application in that image is the real one, with the SDK
tick and `src/core/ota_trial.c` linked, so a trial left alone runs out at its
deadline on the emulated part, with no reset from the harness.

| Link of the round | Under simavr | Where else |
|---|---|---|
| `OTA_BEGIN`/`OTA_DATA`/`OTA_END` over TCP through the W5100 into the 2560's stager and store (`ETH=1`), then tfw-boot's copy and the trial | yes, `test_a_network_staged_image_runs_its_trial` (`boot_harness ... net`): the W5x00 model (`test/model/w5x00_model.c`) on the emulated SPI bus behind D10, beside the NOR part behind D8, and the harness the TCP peer through the model's peer calls; the W5100 only, the board's `ETH_CHIP` | `tfwsim`, `sdk/go/cmd/tfwctl/e2e_ota_test.go`, serial and TCP; the bench |
| the host's `(*Device).StageImage` over the emulated UART into the 2560's stager and store (`OTA_STAGE=1`), then tfw-boot's copy and the trial | yes, `TestOTAStageThroughTfwBoot` against the harness's bridge mode (`boot_harness ... bridge`); the trial state is asserted by the harness, not over the wire | `TestOTAStageAgainstFirmware`, on `tfwsim` |
| an image tfw-boot's own session writes over the emulated UART (`BOOT_OTA=1`, `OTA_STAGE=0`), its trial, then `OTA_AUTH` and `OTA_CONFIRM` on the wire, or no confirm | yes, on the `BOOT_OTA=1` row: `test_a_confirmed_serial_update_settles`, `test_an_unconfirmed_serial_update_swaps_back` | `test_ota_ctl_serial`; `tfwsim-otaboot`, `sdk/go/cmd/tfwctl/e2e_onepath_test.go` |
| tfw-boot reads `MARK` and `STAGE`, checks, copies into the secondary, swaps in, arms `TRIAL`, the application boots | yes, `test_a_store_image_runs_its_trial_and_settles` | `test_boot_stage_2560`, `test_boot_swap` |
| `CONFIRMED` at reset: the floor advances to the version, `GOOD`; the mark is not copied again | yes, same test; the harness leaves `OTA_CONFIRM`'s request record and resets; tfw-boot confirms, settles and clears it | `test_boot_trial`, `test_boot_swap` |
| `OTA_ACTIVATE` and `OTA_CONFIRM` from the application | on the wire at `0x6D` and `0x6E` (decision 8), beside `OTA_INFO` at `0x6C` (`include/tfw/protocol.h`), `OTA_ACTIVATE` with `TFW_FEATURE_OTA_ACTIVATE` and the other two with `TFW_FEATURE_OTA_CTL` (`src/core/commands.def`); `OTA_INFO` serial only, `OTA_ACTIVATE` and `OTA_CONFIRM` over TCP too (`src/proto/link_eth.c`); `boot_harness.c` sends `OTA_ACTIVATE` over the emulated UART | `test_ota_stage`, `test_ota_single`; `tfwsim`, `sdk/go/cmd/tfwctl/e2e_ota_test.go` |
| a trial not confirmed: the reset swaps back, `GOOD` `FAILED`, the marked image not taken again, the floor unmoved | yes, `test_an_unconfirmed_store_image_swaps_back`; the harness forces that reset | `test_boot_swap` |
| the trial deadline: nothing confirms, the application's `ota_trial.c` takes a watchdog reset at `TFW_OTA_TRIAL_TIMEOUT_S` (the board value, 60 s), WDRF in MCUSR at the reset edge and `TFW_RESET_WATCHDOG` in `SYS_INFO`, within one 8 s watchdog period of the deadline (`tfw_hal_reset` disarms the 8 s watchdog before its 15 ms one, which simavr would otherwise not apply); tfw-boot swaps back, `GOOD` `FAILED` | yes, `test_an_unconfirmed_store_image_rolls_back_at_the_deadline`, about 1.05 billion emulated cycles | `test_ota_trial`, `test_boot_trial` |
| a staged byte that fails the hash, an image below the floor: no page written, the primary boots | yes, `test_a_bad_store_image_copies_nothing` | `test_boot_stage_2560` |
| the store is only read by tfw-boot | yes: no erase, no program and no malformed transaction reach the model on any boot | — |
| 32U4 (not the 328P, which has no restore): a trial not confirmed or a pending image refused copies `PREV` back, `GOOD` `FAILED`; a corrupt `PREV` halts | by hand only: the `prev` row (`make integration-test-boot-prev BOARD=atmega32u4`) stays out of CI until the 32U4's `BOOT_STORE=1` row is measured and in `BOOT_SUPPORTED`; two of its three cases meet the re-take gap below | `test_boot_prev` |

The bench repeats the round with the W5x00, the NOR part and the element on a
2560; it is the only place the network leg meets a real controller, a real
network and the W5500.
`tfw_boot_trial_activate` refuses the measurement that last failed its trial
(`TFW_ERR_BAD_STATE`, pinned by `test_boot_trial`), but only the host tests
reach it: the wire's `OTA_ACTIVATE` (`src/core/ota_activate.c`), at `0x6D` on
serial and over TCP, does not check the failed measurement.

Not covered: the 32U4 `PREV` restore on a board or under simavr in CI (above;
the 328P has none, by option (a));
the manifest gate at `OTA_ACTIVATE` under simavr (over `tfwsim` it is
`tfwsim-manifest`, the element tier with `src/core/ota_manifest.c` linked and
`--provision-element`'s TEST image key, derived from a published string, in
slot 2, driven by `tfwctl` in `e2e_ota_manifest_test.go`; every other simulator links
`src/core/ota_manifest_none.c`). `OTA_ACTIVATE` and `OTA_CONFIRM` are admitted over TCP:
`TestEthernetDeviceAdmitsOTAControlButNotAuthOverTCP` pins
`TFW_ERR_AUTH_REQUIRED` for each with no session, and
`TestE2EOTAControlOverTCPNeedsASessionOfItsOwn` pins that a session opened on
serial does not carry to TCP. The failed measurement
is not kept (ADR, open question 10). `OTA_INFO`, `OTA_ACTIVATE` and `OTA_CONFIRM`
are on the wire at decision 8's ids, and `OTA_CONFIRM` leaves the trial
deadline running (#137). `tfwsim` drives the three end to end from `sdk/go`
and `tfwctl` (`sdk/go/cmd/tfwctl/e2e_ota_test.go`) with the platform block in
each state tfw-boot leaves: `OTA_INFO`'s `TRIAL` and fell-back flags,
`OTA_CONFIRM` taken in `TRIAL` and refused in `CONFIRMED` and after a fall-back,
`OTA_ACTIVATE` refused in `TRIAL` and `CONFIRMED`, and
`TFW_ERR_AUTH_REQUIRED` for either sent without `OTA_AUTH`.

The round through the real tfw-boot over `tfwsim`'s pty (#52). Given
`--boot-key FILE` (a 64-byte P-256 public key), and optionally `--app-image
FILE` and `--boot-floor N`, the software-tier `tfwsim` runs tfw-boot, built as
a 328P stage image's boot is (store on, the boot's own OTA session off, P-256
in software, one slot, `boot/hal/host` for its HAL), at power on and at every
`tfw_hal_reset`, keeping the EEPROM, the store and the handoff across it
(`tools/tfwsim/boot_host.c`). The element and auto simulators link
`tools/tfwsim/boot_none.c` and have no bootloader. `TestE2EOTARound*`
(`sdk/go/cmd/tfwctl/e2e_ota_round_test.go`) signs with a fresh key per test
and gives `tfwsim` only the public half: an activated image boots on trial
with the floor unmoved; an unconfirmed trial ends at the next reset in
recovery, `TFW_ERR_BAD_STATE`, as this row has no `PREV`; an image below the
floor is not taken and its `MARK` stays; an activation signed for another
measurement is refused at the take and its `MARK` forgotten.

The fallback flags. The diagram's `flags: refused` and `flags: fell back`
are the platform block's `flags` byte (`TFW_BOOT_EE_O_FLAGS`, inside the CRC)
and `ota_state` `FAILED`. The one bit defined is `TFW_BOOT_EE_FLAG_REFUSED`
(`include/tfw/boot.h`): the 32U4's fall-back (`boot/boot_prev.c`; the 328P
row links no restore)
sets it when the restore followed a refusal at evaluation and clears it when
it followed a trial left unconfirmed, in the same block write that stores
`GOOD` with `FAILED` (`tfw_boot_platform_store_flags`, `boot/boot_store.c`).
`OTA_INFO` reports it as flags bit 1 beside bit 0 (`src/core/ota_ctl.c`,
`SlotRefused` in `sdk/go`), as decision 8 defines them; with `ota_state` not
`FAILED` the bit is not reported. `test_boot_prev` pins both writes,
`test_boot_settle` that the byte survives the block's CRC and a later store,
and `test_ota_stage` the three answers. Two halves do not meet: among the AVR
boards `OTA_INFO` is linked only into a `BOOT_AB` image
(`mk/firmware.mk`), the 2560's, whose swap-back does not set the bit, so there bit 1 stays clear after
a refusal too; and a 328P or 32U4 image, whose tfw-boot writes it, serves no
`OTA_INFO`. Until one of them moves, only `tfwsim` reports bit 1.

What runs of the trial's two layers: `tfw-boot` arms the watchdog at its
longest period (8 s on AVR, `tfw_boot_watchdog_arm`) after `TRIAL` is written
and before the jump, on the trial path only, in `boot_main.c` and in the
recovery session. In the application, `src/core/ota_trial.c` reads the
platform block's `boot_state` before the application's `init`; in `TRIAL` it
re-arms the watchdog, and the superloop pets it and counts
`TFW_OTA_TRIAL_TIMEOUT_S` (60 s on each AVR board with a boot section, ADR
open question 6, settled), resetting into `tfw-boot` at expiry. The
application's `.init3` still disarms the watchdog on every boot, so the
boot's arm covers the window from the jump to `.init3`, and the re-arm covers
the rest of the trial. Of the AVR boards only the 2560 (`BOOT_AB`) links
`ota_trial.c`; the 328P and 32U4 link `ota_trial_none.c`: neither has a `BOOT_STORE=1` row in
`BOOT_SUPPORTED`.

## Trust boundaries

- **The signature, the board id and the floor are the only things the device
  trusts.** The transport, the store, the control plane and the external SPI
  store are not trusted for integrity: any byte of the image can be wrong, and
  the device refuses it. The control plane is trusted only to choose which
  signed image a device runs, and to confirm it.
- **The bootloader is the authority.** Nothing the application decided about an
  image survives into the boot decision except the slot states, and every image
  is evaluated again before it runs.
- **Under TF-M the checks are the secure world's.** Our update partition holds the
  image key and checks the authorization, the trailer and the manifest; it is the
  only caller of TF-M's update service. MCUboot stays the root of trust and checks
  its own signature and the security counter at every boot.
- **The external store is outside the boundary.** The boot copies from it and
  then evaluates the internal copy; it never executes from it. A compromised
  application can corrupt `PREV`. On the 32U4 that leaves no runnable image, and
  recovery needs a programmer (the 328P row keeps no `PREV` to restore; a
  failed activation there is recovered by reflash); on the 2560 the fallback is the other internal
  slot, which the application cannot write.
- **The bootloader is never updated over the wire.** The trailer format a
  deployed `tfw-boot` accepts is fixed for that device's life. Adding the
  board-id check, A/B or the store path is a bench reflash.
- **Anti-rollback is as strong as its counter.** Every AVR board ships the
  element tier, whose monotonic counter holds against code on the device. A soft
  EEPROM floor would stop only a replayed old image arriving over the wire.
- **Activation changes what runs.** `OTA_ACTIVATE` and `OTA_CONFIRM` need the
  operator auth session on an image that links it: the element tier, except
  the ATmega328P's (`TFW_FEATURE_AUTH_SESSION` 0), where `OTA_ACTIVATE` needs
  the `OTA_AUTH` alone, on serial or TCP. On AVR that session opens only over
  serial (`AUTH_CHALLENGE` is not on the Ethernet allow-list,
  `src/proto/link_eth.h`), so on an AVR image with the session activate and confirm
  run over serial; over W5x00 Ethernet they answer `TFW_ERR_AUTH_REQUIRED`
  (`TestE2EOTAControlOverTCPNeedsASessionOfItsOwn`). On a soft-root image,
  `OTA_AUTH` then the control over one TCP connection is accepted. The
  control plane sends them only for a principal holding `ota.activate` or
  `ota.confirm` in the device's tenant.
- **The element's I²C bus** carries the measure and verify results. An
  interposer is the element tier's known risk, as it is on every boot today.

## Alternatives rejected

| Alternative | Rejected because |
|---|---|
| The device verifies the CoRIM | The CoRIM is the verifier's artifact. The device verifies a SUIT subset carrying the same four facts. |
| An SPM entry point in the AVR boot section so the application can stage an image | It voids the BLB1 mode 3 read barrier from inside: the application could reach boot-section code. The secure-boot architecture forbids it, for the same reason it forbids a CDI trampoline. |
| The W5x00 session in the AVR bootloader | Measured: it does not fit either boot section (ADR 6.1). |
| A serial-attached host doing the network side | Every board takes its image over the network itself. |
| A scratch-page swap for the 2560's A/B | One scratch page is erased once per page swapped. A 64 KB slot is 256 pages, and AVR flash is rated for 10 000 erase cycles, so the scratch page wears out in about forty updates. Swap-move shifts the slot by one page instead and wears every page about twice per update. |
| Advancing the floor on the first boot of a new image | The fallback image would then be below the floor and refused, so the device would have nothing to fall back to. |
| More than one trial, or a device-local confirm | One trial; a failure means another OTA round. Confirm follows the control plane's appraisal of the new image's attestation. |
| A pull model: the device downloads from a URL | The device has no HTTP client and no TLS, and it never chooses its own image: that is fleet policy, which is go-trusted-platform's. |
| A store, registry or update server in this repo | go-quicbaas owns the store and go-trusted-platform the endpoint and rollout; a second one here is the duplication L1 forbids. |

## What this deliberately does not do

- **No delta updates.** A delta needs the old image readable at the destination
  and a patcher in the trusted computing base. Whole images only.
- **No encryption of the image.** Confidentiality of firmware is the platform's
  flash-encryption feature where a part has one (ESP32), not this format's. The
  manifest profile therefore takes only the authentication half of SUIT's MTI
  profile.
- **No bootloader update over the wire**, on any class.
- **No partial updates of the application alone.** The image is one
  measurement, firmware and application together.
- **No rollout logic on the device.** The device does not decide when to
  update; it accepts or refuses what it is sent, and the control plane confirms.

## Open questions for the owner

Each is open in the docs named. This page only gathers them. The questions
already decided are recorded in the ADR, "Still PROPOSED: open questions".

1. How the 328P and the 32U4 take an update: the store row of neither fits its
   boot section ([plan 618](../plans/618.md): slice 2 measures, slice 5 decides). With it, how the 32U4's
   restore fits a 4 KB boot section (decided
   for the 328P: option (a), no restore; [Limits and open items](#limits-and-open-items),
   "The store on the 4 KB parts").
2. Whether the soft tier gets a stored key to check the manifest. Decided: no
   key of its own. The ATmega2560's soft row takes no update, and a Cortex-M
   board on `tfw-boot` checks the manifest there, under the image key it already
   links ([plan 1807](../plans/1807.md)). One key per board id signs both the
   trailer and the manifest.
3. The Cortex-M33 path. Every board of the class, the RP2350 included, takes
   TF-M with MCUboot. Decided (ADR open question 9): PSA FWU is the device side
   of `device-ota`, checked in our update partition; `tfw.ParseImage` does not
   read MCUboot's header.
4. Which releases advance a board's eFuse floor on the ESP32-P4. Decided: only
   a release marked as closing a security hole, through `ESP_SECURE_VERSION`
   (ADR decision 5); none before the first v1 production release candidate, no
   fuse burn on any board before it, and a fuse simulation tier first. The
   floor every release raises is the software record in `tfw_floor`
   ([api.md](api.md), "ESP32"). Layer 0 alone raises it,
   after a confirmed trial only. The eFuse floor is a second one, which
   ESP-IDF's bootloader raises where its anti-rollback is on: today the esp32c3
   under QEMU only.
