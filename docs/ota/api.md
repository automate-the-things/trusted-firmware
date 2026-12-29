# OTA — API

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

What is on the wire and in `sdk/go` on main (issues #75, #52, #48). The frames,
the other commands and the vectors are those of
[the wire protocol](../wire-protocol/).

## Wire

An application image built with the stager (`OTA_STAGE=1`, see
[engineering.md](engineering.md)) answers these four commands. An image without
it answers `TFW_ERR_UNKNOWN_CMD` (4). All four are on the Ethernet allow-list
and answer on serial and TCP alike. Multi-byte values are little-endian.

| Id | Command | Request | Reply |
|---|---|---|---|
| `0x68` | `OTA_BEGIN` | `[total_len:4]` | none |
| `0x69` | `OTA_DATA` | `[offset:4][bytes:1..]`, up to `TFW_MAX_PAYLOAD` in all | none |
| `0x6A` | `OTA_END` | none | none |
| `0x6B` | `OTA_STATUS` | none | `[state:1][received:4]` |

`OTA_STATUS`'s `state`:

| Value | State |
|---|---|
| 0 | idle |
| 1 | receiving |
| 2 | complete: the image is verified and staged; it stays 2 after `OTA_ACTIVATE` writes the `MARK`, until the reset |
| 3 | failed |

Status codes (`include/tfw/status.h`) the stager returns:

| Command | Status | When |
|---|---|---|
| `OTA_BEGIN` | `TFW_ERR_RANGE` (11) | `total_len` is not above the trailer's length, is above the store's `STAGE` area, or is not a whole number of `TFW_OTA_PAGE_MAX` (256) pages |
| `OTA_BEGIN` | `TFW_ERR_NO_STORE` (20) | no part answers READ JEDEC ID (0x9F) on the store's select: the manufacturer byte reads 0x00 or 0xFF |
| `OTA_BEGIN`, `OTA_DATA` | `TFW_ERR_NO_STORE` (20) | the part's status register reads WEL clear after WREN, so it would ignore the erase or program; nothing is sent (#234) |
| `OTA_BEGIN` | `TFW_ERR_BAD_STATE` (19) | an image is pending: this boot's `OTA_ACTIVATE` wrote the MARK and the device has not reset since (`src/core/ota_stage.c`). Nothing is erased or written, and `OTA_STATUS` still reads `complete` |
| `OTA_BEGIN` | `TFW_ERR_BAD_STATE` (19) | `TFW_OTA_BEGIN_BUDGET` begins have been taken since the last reset or successful `OTA_ACTIVATE` (`src/core/ota_stage.c`; the peer-binding ADR's decision 1 B, #232). The default is 4 (`include/tfw/config.h`), and a board's `board_profile.h` may set another. The count is in RAM only (`src/core/ota_stage.c`). A reset clears it, and so does a successful `OTA_ACTIVATE`. Nothing is erased, and a transfer that is receiving goes on at its count: resuming it with `OTA_DATA` spends no begin |
| `OTA_DATA` | `TFW_ERR_BUSY` (8) | no transfer is receiving |
| `OTA_DATA` | `TFW_ERR_RANGE` (11) | `offset` is not the received count, or the bytes run past `total_len` |
| `OTA_END` | `TFW_ERR_BUSY` (8) | no transfer is receiving |
| `OTA_END` | `TFW_ERR_FRAMING` (2) | fewer than `total_len` bytes arrived |
| `OTA_END` | `TFW_ERR_UNSUPPORTED` (7) | the trailer's magic or version is wrong, or its board id is not this board's |
| `OTA_END` | `TFW_ERR_RANGE` (11) | the trailer's image length is zero or reaches the trailer |
| `OTA_END` | `TFW_ERR_CRYPTO` (14) | the SHA-256 of the image is not the trailer's measurement |
| any | `TFW_ERR_BAD_ARGC` (5) | the payload length is wrong for the command |

`OTA_BEGIN` while a transfer is receiving refuses a bad `total_len` with
`TFW_ERR_RANGE` before it touches the session, so the running upload goes on at
its received count; a valid `total_len` starts a new session with nothing
received, while this boot's `OTA_BEGIN` budget lasts.

A store failure during `OTA_BEGIN`, `OTA_DATA` or `OTA_END` returns the store
driver's status. A store failure after an accepted `OTA_BEGIN`, and a refused
`OTA_END`, leave the state `failed`; an `OTA_DATA` refused with `TFW_ERR_RANGE`
leaves the transfer receiving at its count. A new `OTA_BEGIN` starts over, if the budget has one left. `OTA_BEGIN` reads the store's
JEDEC ID before it erases anything: a refusal there, or a bus error on that one
transaction, erases nothing and leaves the state `idle`. `OTA_BEGIN` then erases
`MARK` first, so a staged image is never half-replaced.

The stager does not check the signature or the floor. tfw-boot does, at the
next reset ([architecture.md](architecture.md)).

### Activate, confirm and info

ADR decision 8's three control commands (`src/core/commands.def`). `OTA_INFO` is
serial only, except on the ESP32, whose TCP wire admits every command (below); `OTA_ACTIVATE` and `OTA_CONFIRM`, with the `OTA_AUTH` before them,
are on the Ethernet allow-list too, and an authorization
holds only on the connection that sent it. `OTA_ACTIVATE` is linked on
every stager, single-slot or A/B (`TFW_FEATURE_OTA_ACTIVATE`); `OTA_INFO` and
`OTA_CONFIRM` on an image that boots a trial (`TFW_FEATURE_OTA_CTL`), whether
it stages the update or tfw-boot's own serial session installs it; `OTA_AUTH`
with either feature. An image without one answers `TFW_ERR_UNKNOWN_CMD` (4).
An image without the stager has no store to hold a `MARK`: its slot 1 always
returns the platform block's `ota_state`, with `image_version` and
`measurement` zero.

| Id | Command | Request | Reply |
|---|---|---|---|
| `0x6C` | `OTA_INFO` | `[slot:1]`, 0 running or 1 staged | `[slots:1][active:1][flags:1][floor:4][state:1][image_version:4][measurement:32]`, 44 bytes |
| `0x6D` | `OTA_ACTIVATE` | `[mode:1]`: 0 at the next reset, 1 reset now | none |
| `0x6E` | `OTA_CONFIRM` | none | none |

`OTA_INFO`'s `slots` is the number of slots it reports, always 2 (0 the
running image, 1 the staged one), and `active` the slot that runs, always 0
(`src/core/ota_ctl.c`, ADR decision 8). Its `flags`: `0x01` the last trial fell back (`src/core/ota_ctl.c`);
`0x02`, only beside `0x01`, the fall-back followed a refusal at evaluation
rather than an unconfirmed trial (`INFO_FLAG_REFUSED`, `src/core/ota_ctl.c`,
from the platform block's `TFW_BOOT_EE_FLAG_REFUSED`,
`include/tfw/boot.h`, which `boot/boot_prev.c` writes; `SlotRefused` in
`sdk/go`), so a refusal reads `0x03`; `0x04` a trial is running. `floor` is
the rollback floor tfw-boot enforces (`src/core/ota_floor.h`): the element's
counter under an element-tier tfw-boot, and the platform block's floor under a
software-tier one or where an element-tier one found no element. The
application build does not know which tfw-boot is on the part, and its own
`CRYPTO` does not say: on a board that can have either, the image reads the
tier from tfw-boot's handoff at run time (`src/core/ota_floor_auto.c`). There,
`OTA_INFO` answers `TFW_ERR_BAD_STATE` (19) with no handoff from tfw-boot, and
`TFW_ERR_CRYPTO` (14) when the element's counter cannot be read, never the
platform block's floor in its place. For
slot 0, `state` is the platform block's boot state (0 empty, 1 staged, 2 good,
3 trial, 4 confirmed) and `image_version` and `measurement` are zero. For slot 1 it is
4, pending, with the staged image's version and measurement when the store
holds a `MARK`; otherwise the OTA state (0 idle, 1 receiving, 2 verified,
3 failed) and zeros (`include/tfw/boot.h`).

`OTA_ACTIVATE` (`src/core/ota_activate.c`) re-reads and re-verifies the image
`OTA_END` verified and writes `MARK`; mode 1 then resets the device after the
reply, with the application stopped for an update (`tfw_app_before_update`,
then `tfw_app_shutdown`) and no update request armed; mode 0 resets nothing,
and the `RESET` mode 0 that later installs the image stops the application
the same way (`tfw_stage_install_pending`). While that activation is pending,
an `OTA_ACTIVATE` with the same `[mode:1]` and no `OTA_AUTH` since the
pending activation is a retry: it re-verifies nothing, writes nothing and
answers success (`src/core/ota_activate.c`). One after a new `OTA_AUTH`, with the same signature or another, is a
new activation attempt, and it and any other mode answer `TFW_ERR_BAD_STATE`.
`OTA_CONFIRM` (`src/core/ota_ctl.c`) writes the confirm request for the
running image, bound to its measurement, and leaves the trial deadline
running (#137), so the trial ends in a reset either way and tfw-boot settles it
at that reset. `OTA_CONFIRM` stores the held confirm signature in the
75-byte confirm request at EEPROM `0x0EA`–`0x134`, and tfw-boot verifies it
with the image path's key before it settles the trial; a wrong or missing
signature rolls the trial back (#231,
[architecture.md](architecture.md), "The confirm keeps the trial deadline").
That record ends tfw-boot's EEPROM at `0x140` (`TFW_BOOT_EE_LEN`) on every
board, and the network block (`TFW_NETCFG_ADDR`, `include/tfw/eth.h`) starts
there. A device with no valid block there is provisioned with
`tfwctl netcfg set`.

| Command | Status | When |
|---|---|---|
| `OTA_INFO` | `TFW_ERR_RANGE` (11) | `slot` is above 1 |
| `OTA_INFO` | `TFW_ERR_CRYPTO` (14) | the floor in force cannot be read, on an image for a board that can have an element-tier tfw-boot, whatever its `CRYPTO`: the handoff's tier is the element and the element does not wake or its boot counter cannot be read, or the tier is one this image has no floor for. An image for a board with no element tier reports the platform block's floor and never answers it |
| `OTA_INFO` | `TFW_ERR_BAD_STATE` (19) | on a `CRYPTO=auto` image, no running image was handed off by tfw-boot |
| `OTA_ACTIVATE` | `TFW_ERR_RANGE` (11) | `mode` is above 1 |
| `OTA_ACTIVATE`, `OTA_CONFIRM` | `TFW_ERR_AUTH_REQUIRED` (17) | on an image that links the auth session (`TFW_FEATURE_AUTH_SESSION`), outside an operator session; on every tier (#137), when no `OTA_AUTH` immediately precedes it and, for `OTA_ACTIVATE`, no activation is pending (the two rows below) |
| `OTA_ACTIVATE` | `TFW_ERR_BAD_STATE` (19) | a trial is running or confirmed and not yet settled; no image is complete; or the staged image no longer hashes to the one `OTA_END` verified |
| `OTA_ACTIVATE` | `TFW_OK` (0) | an activation is pending, no `OTA_AUTH` has arrived since it, and this request's `[mode:1]` is its mode: the same authenticated exchange again, whose reply was lost. The mode is held in RAM (`src/core/ota_activate.c`, set there); that an `OTA_AUTH` arrived is held in RAM too (`src/core/ota_auth.c`, set by every `OTA_AUTH`, cleared by the activation at `src/core/ota_activate.c`); both are checked at `src/core/ota_activate.c`, after the gate and trial checks above. On an image that links the auth session, the operator session is still required. It is an idempotent retry: nothing is re-verified or written, and mode 1 schedules no second reset |
| `OTA_ACTIVATE` | `TFW_ERR_BAD_STATE` (19) | an activation is pending and an `OTA_AUTH` has arrived since it, whether its signature is the pending one's or another: a new activation attempt; or `mode` is not its mode (`src/core/ota_activate.c`). Nothing is written, and the pending `MARK` keeps the first signature |
| `OTA_ACTIVATE` | `TFW_ERR_RANGE`, `TFW_ERR_UNSUPPORTED`, `TFW_ERR_CRYPTO`, `TFW_ERR_PROTECTED_REGION` | on a board that links the manifest reader (the ATmega2560's `atecc608a` and `auto` images), the SUIT-subset manifest does not hold, nothing written: [architecture.md](architecture.md)'s refusal table; `TFW_ERR_PROTECTED_REGION` when its sequence is not the trailer's version or is below the platform block's rollback floor |
| `OTA_CONFIRM` | `TFW_ERR_BAD_STATE` (19) | no trial is running, or no running image was handed off by tfw-boot |
| any | `TFW_ERR_BAD_ARGC` (5) | the payload length is wrong for the command |

An EEPROM failure, or a store failure while `OTA_ACTIVATE` writes the held
signature, returns the driver's status. On an external store, a failure of the
re-read or of the `MARK` write in `OTA_ACTIVATE` answers `TFW_ERR_BAD_STATE`
(`src/core/ota_activate.c`).

### EEPROM_WRITE on the network block (#233)

The peer-binding ADR's decision 2 B. An `EEPROM_WRITE` whose range overlaps
the network block, `[TFW_NETCFG_ADDR, TFW_NETCFG_ADDR + TFW_NETCFG_LEN)`,
calls `tfw_auth_gate` before it writes. A write that only touches the bytes
either side does not.

| Command | Status | When |
|---|---|---|
| `EEPROM_WRITE` | `TFW_ERR_AUTH_REQUIRED` (17) | the range overlaps the network block and the gate refuses (`src/caps/storage.c`): on an image that links the auth session, outside an operator session. Nothing is written. An image without it (the soft tier, `CRYPTO=none`) links a gate that admits every write |

### Authorization by the row key (#137)

Option (a) of #137. On the soft tier the auth gate passes with no session (`src/core/auth_session_none.c`,
`src/core/auth_session_auto.c`) before `tfw_otactl_cmd_activate`
(`src/core/ota_activate.c`) and `tfw_otactl_cmd_confirm`
(`src/core/ota_ctl.c`), so each command needs an authorization
that tfw-boot checks with the row's verification key, the key that verifies the
staged image. One gate on every tier, with no session, no nonce and no TRNG.

**What is signed.** A COSE_Sign1 (RFC 9052 §4.2) with ES256 (RFC 9053 §2.1),
the protected header `h'A10126'` the SUIT manifest already uses, no external
AAD, and a detached payload (RFC 9052 §2: the payload is `nil` on the wire and
the device rebuilds it from what it already holds). The device sends the
64-byte `r||s` only. The bytes signed are the Sig_structure (RFC 9052 §4.4):

```
["Signature1", h'A10126', h'', bstr .cbor payload]
activate payload: ["tfw-ota-activate", measurement: bstr32, version: uint, mode: uint]
confirm payload:  ["tfw-ota-confirm",  measurement: bstr32, version: uint]
```

- The text string is the domain separation: a confirm signature never
  activates, and an activate signature never confirms.
- `measurement` is the staged image's SHA-256, the trailer measurement
  `OTA_END` verified; for confirm, the running image's, which tfw-boot handed
  off. `version` is that image's trailer `image_version`.
- `mode` is the activate request's byte, so the signer decides whether the
  device resets now.
- **Replay** is stopped by the version against the anti-rollback floor, not by a
  boot counter. tfw-boot already holds both and refuses an image below the
  floor; the floor advances at every confirm, so an authorization for any older
  image is dead once a newer one confirms. The measurement binds it to one
  image, and the key, one per board id, to one board class. A boot counter would
  need a persistent counter and a read round trip before every signature. What
  remains: an authorization replays only for the same image at the same
  version, which its signer already approved once.
- No SUIT construct covers this: SUIT authenticates a manifest
  (draft-ietf-suit-manifest-38 §8.3), and a second envelope with an invoke
  sequence per command would put the envelope parser on the boot path. COSE_Sign1
  over a fixed payload reuses the manifest's algorithm, header and key.

**Who signs.** go-xkms's signing service, which holds the row key; neither this
project nor `sdk/go` holds a private key. go-trusted-platform's `device-ota`
seam builds the Sig_structure, has go-xkms sign it, and sends the signature.

**Where the signed fields come from.** The signer signs
the identity of the image it built and staged, not what the device reports:

| Field | Source |
|---|---|
| `measurement` (activate) | the SHA-256 of the image the host staged, its trailer `measurement`, the value `OTA_END` verified |
| `version` (activate) | that image's trailer `image_version` |
| `mode` (activate) | the host's choice, the byte it sends in `OTA_ACTIVATE` |
| `measurement`, `version` (confirm) | the same image's trailer values: the image the host activated, now running its trial |

`OTA_INFO` is not the source and cannot be: slot 0 reports zero version and
measurement, and slot 1 reports them only once `MARK` exists, after the
activation being authorized. It is a check after the fact: the host may read it
to see that the device runs, or has staged, the image it signed for. A
signature over any other values fails at tfw-boot, as a wrong key does.

**The wire.** `TFW_MAX_PAYLOAD` is 64 (`include/tfw/config.h`), so
`[mode:1][sig:64]` does not fit. The signature arrives in a new command, the
next free id; no request format changes:

| Id | Command | Request | Reply |
|---|---|---|---|
| `0x6F` | `OTA_AUTH` | `[sig:64]`, ES256 `r\|\|s` | none |

`OTA_AUTH` holds the signature in RAM for the next command only; any command
consumes or discards it. `OTA_ACTIVATE` with `[mode:1]` and `OTA_CONFIRM` with
no payload keep their ids and formats and take the held signature; without one
they answer `TFW_ERR_AUTH_REQUIRED` (17). An older host's 1-byte `[mode]`
therefore gets a defined refusal with an existing status code, and an older
image answers `OTA_AUTH` with `TFW_ERR_UNKNOWN_CMD` (4). An image that links the
auth session keeps it and adds this check: a session alone does not activate.
The application does not verify (the soft provider has no image verifier,
`src/crypto/soft/provider.c`); it stores the signature with what it writes,
and tfw-boot decides ([architecture.md](architecture.md), "Authorization").

### ESP32: the session on `esp_ota` (#48)

An ESP32 image stages through ESP-IDF's `esp_ota`
(`src/hal/esp32/hal_ota.c`; [the ESP32-P4 design](../esp32-p4/architecture.md)
§2.3), not through an
external store. The commands, ids and formats are those above. The ESP32 image
links `src/proto/link_serial.c`, so its TCP wire admits every command it links:
all eight, `OTA_AUTH`, `OTA_ACTIVATE`, `OTA_CONFIRM` and `OTA_INFO` with the
four of the session.

`total_len` and `offset` are u32, so they address the whole slot: `0x600000` on the esp32p4-poe and
`0x1E0000` on esp32-qemu (each board's `partitions.csv`).
`OTA_BEGIN` takes the slot ESP-IDF names next
(`esp_ota_get_next_update_partition`) and opens it with
`OTA_WITH_SEQUENTIAL_WRITES`: each sector is erased as `OTA_DATA` reaches it,
so no single command waits on the erase of the whole slot. `total_len` has no
page rule. Where the statuses differ from the table above:

| Command | Status | When |
|---|---|---|
| `OTA_BEGIN` | `TFW_ERR_BAD_STATE` (19) | the running image is a trial (`ESP_OTA_IMG_PENDING_VERIFY`), as tfw-boot refuses a session during one; or an `OTA_ACTIVATE` is waiting for the reset (`tfw_stage_install_pending`), whose slot `esp_ota_begin` would erase |
| `OTA_BEGIN` | `TFW_ERR_BAD_STATE` (19) | the per-boot budget is spent, as above (`src/hal/esp32/hal_ota.c`, `tfw_stage_cmd_begin`, against `TFW_OTA_BEGIN_BUDGET`). It is counted in RAM in the static `begins`, with no NVS key, cleared by a reset (`tfw_stage_init`) and by a successful activate (`tfw_stage_activate`), and refused before `esp_ota_begin` erases. The session that is receiving is kept |
| `OTA_BEGIN` | `TFW_ERR_RANGE` (11) | `total_len` is not above the trailer's length, or is above the slot |
| `OTA_BEGIN` | `TFW_ERR_UNSUPPORTED` (7) | the partition table has no slot to update |
| `OTA_DATA` | `TFW_ERR_CRYPTO` (14) | the first byte is not the ESP image magic (`ESP_ERR_OTA_VALIDATE_FAILED`) |
| `OTA_DATA` | `TFW_ERR_RANGE` (11) | as above, or the write runs past the slot |
| `OTA_END` | `TFW_ERR_CRYPTO` (14) | `esp_ota_end`'s image check fails: the image's structure, its SHA-256 or, under secure boot, its signature |

`OTA_END` still means "every byte arrived". ESP-IDF's check is a stronger
refusal on top of that, with the existing verify-failure status; it does not
change what an accepted `OTA_END` means. Any other ESP-IDF error answers
`TFW_ERR_INTERNAL` (18). An ESP-IDF failure after an accepted `OTA_BEGIN`, and
a refused `OTA_END`, leave the state `failed`; an `OTA_DATA` refused with
`TFW_ERR_RANGE` leaves the transfer receiving at its count. A new `OTA_BEGIN`
starts over, as above.

**Activate.** `OTA_ACTIVATE` takes the held `OTA_AUTH` signature, re-checks
the completed slot as layer 0 will (trailer, board id, the floor, the
measurement against the slot's SHA-256), writes the signature and `mode` to the
`tfw_auth` partition and sets the slot to boot with
`esp_ota_set_boot_partition`; mode 1 then resets after the reply. The
session's state is in RAM, so `OTA_ACTIVATE` follows `OTA_END` with no reset
between. The application does not verify the signature. At the next reset ESP-IDF's
bootloader marks the new slot `ESP_OTA_IMG_PENDING_VERIFY`, and layer 0
(`boot/hal/esp32/boot_l0.c`) verifies the activate Sig_structure over the
trailer's measurement and version with the image key before it runs the trial.
A refused trial is not run: layer 0 boots the slot that ran before, and the next
reset finds the entry still pending and ESP-IDF marks it `ESP_OTA_IMG_ABORTED`.

**Confirm.** `OTA_CONFIRM` on a trial (`tfw_otactl_cmd_confirm`) takes the held
`OTA_AUTH` signature and writes the confirm request: magic, the
running image's SHA-256, the signature and a CRC, to the `tfw_auth` partition
at `TFW_BOOT_AUTH_CONFIRM_AT`. The application does not verify the signature
and never calls `esp_ota_mark_app_valid_cancel_rollback`: the trial stays on,
and its deadline still resets the board at `TFW_OTA_TRIAL_TIMEOUT_S` (60 s on
both ESP32 boards, `src/core/ota_trial.c`). At the next reset layer 0
(`settle_trial` in `boot/hal/esp32/boot_l0.c`) finds the entry
`ESP_OTA_IMG_PENDING_VERIFY`, re-checks the slot, reads the request
(`tfw_l0_confirm_read`) and verifies its signature over the slot's measurement
and version with the image key (`tfw_l0_confirmed`); only then does it raise its floor to the slot's
version (`tfw_l0_floor_commit`, **Layer 0's floor**, below) and, after that,
write the otadata entry `ESP_OTA_IMG_VALID`. Whatever the outcome it clears
`tfw_auth` (`tfw_l0_auth_clear`). A request that is missing or does not verify,
or a floor or otadata write that fails, leaves the entry pending, and ESP-IDF aborts it
and rolls back to the slot that ran before; a trial nobody confirms ends the
same way.

**Anti-rollback.** `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE` is on for every ESP32
board (`mk/arch/esp32/sdkconfig.defaults`). ESP-IDF's anti-rollback is on where the board profile names the target
in `ESP_ANTI_ROLLBACK_TARGETS`: the esp32c3 under QEMU only, whose eFuses
are a file. The build stamps two numbers: `ESP_IMAGE_VERSION` into the
trailer's `image_version`, and there `ESP_SECURE_VERSION` into the app's
`secure_version` (default 1; the build refuses one above 16 or above
`ESP_IMAGE_VERSION`). `OTA_ACTIVATE` and layer 0 refuse an image whose
`secure_version` is above its trailer's `image_version`
(`TFW_ERR_PROTECTED_REGION`, 16): the eFuse never rises past what the signed
trailer names. `OTA_ACTIVATE` also refuses a `secure_version` above 16, the bits
the eFuse has for it, with `TFW_ERR_RANGE` (11). A release keeps
`ESP_SECURE_VERSION` unless it closes a security
hole, so most releases burn nothing.
ESP-IDF's bootloader raises the eFuse floor to the image's `secure_version` as it
loads the entry layer 0 wrote `ESP_OTA_IMG_VALID` (`test/integration/esp32/qemu_test.py`,
step 11). No application code raises it. On a real board no release advances the eFuse
floor before the first v1 production release candidate, and a fuse simulation
tier comes first; no board's eFuses are burned before it, and the floor is the software record in `tfw_floor`.

**Layer 0's floor.** Layer 0 keeps its own rollback floor in the `tfw_floor`
partition (data subtype `0x44`, 8 KB, not encrypted; both `partitions.csv`).
It holds two 7-byte records, one at the start of each 4 KB sector: magic
`0xF1`, the floor as a little-endian u32, and a CRC-16. The floor is the higher
valid copy; both erased is floor 0, and so is one damaged beside one erased
(only a power cut in the first raise leaves that). Two damaged copies, or a
missing partition, refuse every slot rather than reading as 0. Layer 0's gate
refuses a slot whose trailer version is below it. Layer 0 raises the floor
only when it has verified the trial's confirm: it writes the new value to the
older copy, reads it back, and only then marks the slot
`ESP_OTA_IMG_VALID`; if the floor write fails, the trial is not confirmed.
The `tfw_auth` sector is cleared last. The eFuse floor counts in layer 0 only
in a build with `TFW_L0_FUSE_FLOOR=1`. `mk/arch/esp32-targets.mk` sets that
only where `ESP_ANTI_ROLLBACK` is set, the esp32c3 under QEMU, and
there each floor is held against its own number: the record against
`image_version`, the eFuse against `secure_version`. `OTA_ACTIVATE` holds the
same two; it and `OTA_INFO` in the application read the record through layer
0's parser (`boot/hal/esp32/l0_floor.c`), and `OTA_INFO`'s `floor` is the
record alone. The
application never writes `tfw_floor`; the writer, `l0_floor_store.c`, links
into the bootloader only. A damaged record, or a `tfw_floor` that cannot be
read, answers `TFW_ERR_CRC` (1) from both commands. An application on a board
whose table has no `tfw_floor` falls back to the eFuse secure version, that
bootloader's floor. Under anti-rollback that bootloader boots only an image
whose `secure_version` and `image_version` are equal, so on such a board
`OTA_ACTIVATE` takes no other. It keeps no record, so the 16-step bound below
does not apply there.

| Command | Status | When |
|---|---|---|
| `OTA_ACTIVATE` | `TFW_ERR_RANGE` (11) | `mode` is above 1; or the slot's image is not one ESP-IDF can describe, has no appended SHA-256, runs on past the uploaded length, or leaves no room in it for the rest of the sealed image: the trailer, the envelope, the padding and the signature sector; or the envelope's length is 0 or above 320 (`TFW_SUIT_ENVELOPE_MAX`); or the trailer's version is more than 16 (`TFW_BOOT_FLOOR_MAX_STEP`) above the `tfw_floor` record, further than layer 0 raises it at one confirm; or, under anti-rollback, the app's `secure_version` is above 16. Nothing is written |
| `OTA_ACTIVATE`, `OTA_CONFIRM` | `TFW_ERR_AUTH_REQUIRED` (17) | no `OTA_AUTH` immediately precedes it and, for `OTA_ACTIVATE`, no activation is pending |
| `OTA_ACTIVATE` | `TFW_ERR_BAD_STATE` (19) | the session is not complete, the running image is a trial, or ESP-IDF refuses the boot partition |
| `OTA_ACTIVATE` | `TFW_OK` (0) | an activation is pending (the boot partition is the completed slot), no `OTA_AUTH` has arrived since it, and `mode` is the pending one's: a retry, as above. The mode is held in RAM (`src/hal/esp32/hal_ota.c`, the static `activated`, set by `tfw_otactl_cmd_activate` after `tfw_stage_activate` succeeds, the `OTA_AUTH` then cleared by `tfw_ota_auth_settle`) and both are checked in `tfw_otactl_cmd_activate` while `tfw_stage_install_pending` holds, before the slot is re-checked. Nothing is written to `tfw_auth` and the boot partition is not set again |
| `OTA_ACTIVATE` | `TFW_ERR_BAD_STATE` (19) | an activation is pending and an `OTA_AUTH`, with any signature, has arrived since it, or `mode` is not its mode (`src/hal/esp32/hal_ota.c`, `tfw_otactl_cmd_activate`) |
| `OTA_ACTIVATE` | `TFW_ERR_UNSUPPORTED` (7) | the trailer's magic or version is wrong, or its board id is not this board's |
| `OTA_ACTIVATE` | `TFW_ERR_PROTECTED_REGION` (16) | the trailer's version is below the floor (layer 0's, above); under anti-rollback, also when the app's `secure_version` is above the trailer's version or below the eFuse, or, with no `tfw_floor`, is not the trailer's version |
| `OTA_ACTIVATE`, `OTA_INFO` | `TFW_ERR_CRC` (1) | `tfw_floor` holds a damaged record and no valid one, or cannot be read |
| `OTA_ACTIVATE` | `TFW_ERR_CRYPTO` (14) | the trailer's image length or measurement is not the slot's |
| `OTA_CONFIRM` | `TFW_ERR_BAD_STATE` (19) | the running image is not a trial |
| `OTA_CONFIRM` | `TFW_ERR_INTERNAL` (18) | ESP-IDF names no running partition, or cannot describe the running image (`esp_ota_get_partition_description`, `esp_partition_get_sha256` or `esp_image_get_metadata` fails), so no request is written; a failed write of the request answers its status, as below. Either way the trial stays on |
| `OTA_INFO` | `TFW_ERR_INTERNAL` (18) | ESP-IDF names no running partition, one of those three calls fails on the image asked for, or slot 1's image runs on past the uploaded length |

A failed write to `tfw_auth` returns its status, and a failed read
`TFW_ERR_INTERNAL` (18).

`OTA_INFO` on the ESP32:

- `slots` is 2 and `active` is 0. `floor` is layer 0's floor, as above (the
  eFuse secure version where there is no `tfw_floor`). The application never
  writes it; layer 0 raises it at a verified confirm.
- `flags`: `0x04` when the running slot is `ESP_OTA_IMG_PENDING_VERIFY`, and
  `0x01` when the other slot is `ESP_OTA_IMG_ABORTED` or `ESP_OTA_IMG_INVALID`.
  It is `0x03` while the other slot is still `ESP_OTA_IMG_PENDING_VERIFY` as
  this one runs: layer 0 refused that trial at its one boot. After the next
  reset that slot is `ESP_OTA_IMG_ABORTED` and reads `0x01`.
- Slot 0 is the running partition. Its `state` is 3 (trial) or 2 (good), and
  its `image_version` and `measurement` are real: the trailer's
  `image_version` (0 for an image with no trailer) and the image's SHA-256.
- Slot 1 is the session's slot. `state` is the OTA state. Once that state is
  complete, `image_version` and `measurement` are the slot's; until then both
  are zero. A trailer counts only inside the uploaded length: `image_version`
  is 0 for an image uploaded without one, whatever an earlier upload left
  after it. An image that runs on past the uploaded length is refused with
  `TFW_ERR_INTERNAL`: after a short upload the slot keeps an earlier image's
  bytes there, its digest among them. `OTA_ACTIVATE` holds the whole sealed
  image, the signature sector included, to the same length; `OTA_INFO` does
  not look past the trailer.

## `sdk/go`

`sdk/go/ota.go`, on `*tfw.Device` (and on `*tfw.TCPDevice`, which embeds it):

| Name | Does |
|---|---|
| `OTABegin(ctx, total uint32) error` | `OTA_BEGIN` |
| `OTAData(ctx, offset uint32, data []byte) error` | one `OTA_DATA` |
| `OTAEnd(ctx) error` | `OTA_END` |
| `OTAStatus(ctx) (OTAState, uint32, error)` | `OTA_STATUS`: the state and the received count |
| `StageImage(ctx, image []byte) error` | `OTA_BEGIN`, then `OTA_DATA` in chunks of `OTAChunk` (60) bytes, then `OTA_END` |
| `OTAInfo(ctx, slot byte) (*SlotInfo, error)` | `OTA_INFO`; `SlotFellBack`, `SlotRefused` and `SlotTrial` are its flags |
| `OTAAuth(ctx, sig [OTAAuthSigLen]byte) error` | `OTA_AUTH` |
| `OTAActivate(ctx, mode byte) error` | `OTA_ACTIVATE`; a `mode` above `OTAActivateResetNow` is refused before any frame goes out |
| `OTAConfirm(ctx) error` | `OTA_CONFIRM` |
| `Activate(ctx, now bool) error`, `Confirm(ctx) error` | `OTAActivate` and `OTAConfirm` under the ADR's names |

`OTAState` has `OTAIdle`, `OTAReceiving`, `OTAComplete` and `OTAFailed`, the
values above. `StageImage` sends the image as given: it neither pads it nor
checks its trailer. It refuses an empty image with `StatusErrRange` before any
frame goes out. `Upload` (`sdk/go/upload.go`) runs the same session and resumes
it. A device status comes back as the SDK's status error.

The same calls drive tfw-boot's own serial session, which takes the same four
commands.
