# OTA — user guide

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

Staging an image into the external store of an ATmega2560.
`tfwctl ota-stage <image>` and `tfwctl ota-status` stage an image and read the
session, and `tfwctl ota-activate --sig=... [now]` takes it
([cli.md](../wire-protocol/cli.md)); the steps below also use `sdk/go`.

## What you need

- An Arduino Mega 2560 with an SPI NOR part on D8 (`TFW_OTA_STORE_CS_PIN`). The
  store holds the image in its `STAGE` area, 65 536 bytes from address
  `0x000000` (`TFW_OTA_STORE_STAGE_ADDR`, `TFW_OTA_STORE_STAGE_LEN`), and the
  `MARK` record at `0x011000` (`TFW_OTA_STORE_MARK_ADDR`).
- The ATECC608C for the element tier.
- tfw-boot built on the store row and written over ISP:

  ```sh
  make bootloader BOARD=atmega2560 BOOT_TIER=atecc608a BOOT_MEASURE=atecc608a \
       BOOT_SIG=atecc608a BOOT_OTA=0 BOOT_STORE=1
  make boot-flash BOARD=atmega2560 ...   # the same settings
  ```

- An application image with the stager: `ETH=1` links it, and `OTA_STAGE=1`
  does on a serial-only image ([engineering.md](engineering.md)).
- The new image: trailer v1 with this board's id (`0x02`), signed for the
  element tier, padded to whole 256-byte pages with its trailer last. This
  project does not sign images; the key is go-xkms's.

## Seal the image

The build writes the trailer, and go-xkms signs it. `IMAGE_FLAGS` defaults to
`0x00`; `0x01` marks a development image.

```sh
make image-tbs BOARD=atmega2560 CRYPTO=<tier> IMAGE_VERSION=<n>
# build/release/atmega2560-<tier>.tbs: the 48-byte signed span, this
# board's id in byte 6. go-xkms signs it with ES256 and returns the raw
# 64-byte r||s signature.
# The atecc608a and auto tiers only: the SUIT manifest, which the device
# checks at OTA_ACTIVATE. image-seal refuses without it.
make suit-tbs BOARD=atmega2560 CRYPTO=<tier> IMAGE_VERSION=<n>
# build/release/atmega2560-<tier>.suit-tbs: go-xkms signs it, r||s.
make suit-envelope BOARD=atmega2560 CRYPTO=<tier> SUIT_SIG=<r||s file>
# build/release/atmega2560-<tier>.suit
make image-seal BOARD=atmega2560 CRYPTO=<tier> IMAGE_SIG=<sig.bin>
# build/release/atmega2560-<tier>.stream  what ota-stage sends
# build/release/atmega2560-<tier>.region  the application region, for
#                                         tfw-boot's serial session
# build/release/atmega2560-<tier>.signatures.json  the signature class record
```

The signature class record is read from the sealed stream. It has one entry
for the trailer's signature and, where the stream carries an envelope, one for
the manifest's: what it covers, its algorithm, and its class, `classical` or
`hybrid`. The two signatures of a hybrid manifest are one entry,
`ECDSA-SHA256+HSS-LMS`. The record does not say that a signature verifies: the
sealer holds no public key, and the device checks. A stream that does not parse
leaves no record. `image-seal classes <stream> <signatures.json>` writes the
record of a stream on its own.

On the `atecc608a` and `auto` tiers the board sets `OTA_MANIFEST := 1`
(`boards/atmega2560/profile.mk`), so the stream carries the SUIT envelope,
and `suit-tbs` takes the same `IMAGE_VERSION`: the manifest's sequence number
must equal it, or the device refuses the image.

On a hybrid board, whose profile names a post-quantum algorithm
(`TFW_SUIT_PQ_ALG`), the manifest takes two signatures and the steps become:

```sh
make suit-tbs BOARD=<board> CRYPTO=<tier> IMAGE_VERSION=<n>
# .suit-tbs     go-xkms signs it with ES256, r||s
# .suit-tbs-pq  go-xkms signs it with the board's algorithm
make suit-envelope BOARD=<board> CRYPTO=<tier> \
     SUIT_SIG=<r||s file> SUIT_SIG_PQ=<signature file>
```

`SUIT_SIG_PQ` is the raw signature, at most the board's `TFW_SUIT_PQ_SIG_MAX`
bytes: 1776 for HSS/LMS. `suit-envelope` stops and names the one that is
missing. Any other board takes one signature: `suit-tbs` removes a
`.suit-tbs-pq` that an earlier hybrid build left beside the image, and
`suit-envelope` refuses a `SUIT_SIG_PQ`. No board in this repository is hybrid
yet.

`image-tbs` and `image-seal` refuse what tfw-boot would refuse: an empty image or one that reaches the
trailer, version 0, a flag trailer v1 does not define, a board with no
tfw-boot row, and a span for another image. The signature is not checked
until the device checks it. `IMAGE_VERSION` must not be below the board's
floor, or tfw-boot refuses the image. A board with no tfw-boot row that takes
its update through TF-M is sent to `make tfm-ota-image`, below: BL2 refuses the
raw image.

## Build an update for a TF-M board

On a board TF-M's BL2 starts, two checks stand between a download and the
running image: the device's own, over the trailer and the SUIT manifest, and
BL2's, over MCUboot's signature. `make tfm-ota-image` builds one stream both
read. It needs the board's `make tfm-secure` build in `TFM_WORK`, and refuses a
board whose `profile.mk` does not name `TFM_OTA_SRCS`. No board names it yet.

The signatures are made outside the build, so it runs twice:

```sh
make tfm-ota-image BOARD=<board> TFM_WORK=<dir> IMAGE_VERSION=<n> IMAGE_FLAGS=0x01
# <dir>/tfw-ns/tfw_ns_update.bin       the image, signed for BL2
# <dir>/tfw-ns/tfw_ns_update.suit.tbs  the manifest's span: go-xkms signs it, r||s
# <dir>/tfw-ns/tfw_ns_update.tbs       the trailer's span: go-xkms signs it, r||s
make tfm-ota-image BOARD=<board> TFM_WORK=<dir> IMAGE_VERSION=<n> IMAGE_FLAGS=0x01 \
     SUIT_SIG=<r||s file> IMAGE_SIG=<r||s file>
# <dir>/tfw-ns/tfw_ns_update.stream    what ota-stage sends
```

The second run seals the image the first one signed, and refuses if either span
is not that image's, or if `IMAGE_VERSION` or `IMAGE_FLAGS` has changed since.
The image is signed for BL2 with the TF-M build's development key, so it is a
development image: both runs refuse an `IMAGE_FLAGS` without bit 0, the default
`0x00` included, and a production key never signs its spans.

Two first runs at once in one `TFM_WORK` do not mix: one of them fails, and is
run again.

For development, `bench-sign` makes both signatures, in place of go-xkms:

```sh
make bench-sign BENCH_KEY=<key.pem> SUIT_OUT=<dir>/tfw-ns/tfw_ns_update.suit
# writes tfw_ns_update.suit.sig, for SUIT_SIG
make bench-sign BENCH_KEY=<key.pem> SUIT_OUT=<dir>/tfw-ns/tfw_ns_update
# writes tfw_ns_update.sig, for IMAGE_SIG
```

`IMAGE_VERSION` is a decimal number from 1 to 4294967295, and the one version of
the update: the trailer's `image_version`, the manifest's sequence number and
MCUboot's security counter. MCUboot's version string is made from it, so 7 is
`0.0.7+0`. `make tfm-ns-image` takes it too, for the image that is flashed;
without it, that image carries the TF-M build's own version and counter.

BL2's signature is made with TF-M's public development key: the image is for a
development board only. The update is not padded to the slot and not marked
confirmed, as the flashed image is, so BL2 starts it on trial and goes back to
the image before it unless the update confirms itself.

## Stage the image

From a shell, over serial ([cli.md](../host-sdk/cli.md)):

```sh
tfwctl <port> ota-stage <image>    # OTA_BEGIN, OTA_DATA…, OTA_END, then OTA_STATUS
complete, <n> bytes received

tfwctl <port> ota-status           # the session's state, printed the same way
```

The state is `idle`, `receiving`, `complete` or `failed`; `-json` prints
a JSON object with `received` and `state` instead. tfwctl does not parse the
image: the device gates it. A refusal, a transport error or an unreadable file
prints `tfwctl: <error>` on stderr and exits 1; a wrong argument count exits 1
with the verb's usage.

`ota-stage` stages through `Upload` and prints its progress on stderr,
`ota-stage: <sent>/<total> bytes`. When an `OTA_DATA` fails, it asks
`OTA_STATUS` where the session stands and, while the device is still
`receiving`, goes on from the device's count, so no accepted byte is sent
twice. A new `ota-stage` run sends `OTA_BEGIN` and starts over from byte 0.

From a program, over serial or TCP, use `sdk/go`. Over serial, wrap the port in
any `io.ReadWriter`; over TCP, accept the device's connection on the endpoint
port its network block names
([Ethernet user guide](../ethernet-transport/user.md)).

```go
// serial
dev := tfw.New(port)

// or TCP: the device dials in
l, err := tfw.Listen(":<endpoint port>")
dev, err := l.Accept() // *tfw.TCPDevice, which embeds *tfw.Device

err = dev.StageImage(ctx, image)
state, received, err := dev.OTAStatus(ctx) // OTAComplete, len(image)
```

`StageImage` returns the device's status when it refuses the image; the codes
are in [api.md](api.md). A refused or interrupted transfer leaves no `MARK`, and
the running image is untouched. Start again with `tfwctl ota-stage` or
`StageImage`; `Upload` is `StageImage` that resumes within the session.

## Activate the image

A staged image is not taken by itself: `OTA_END` leaves it verified in RAM and
writes no `MARK`, so a reset after staging alone boots the running image again.
The operator, or the control plane after its checks, activates it. The device
needs `OTA_AUTH` with the row key's ES256 signature (64 bytes `r||s`, over the
staged image's measurement and version and the mode; [api.md](api.md),
"Authorization by the row key") immediately before `OTA_ACTIVATE`. tfwctl signs
nothing: the signature comes from the row key's holder, as `--sig=<128 hex
digits>` or `--sig-file=<path>`, and without one tfwctl sends nothing and
exits 1.

```sh
tfwctl <port> ota-activate --sig-file=<sig>       # OTA_AUTH, OTA_ACTIVATE mode 0: taken at the next reset
activated; taken at the next reset

tfwctl <port> ota-activate --sig-file=<sig> now   # mode 1: the device resets after its reply
activated; the device resets now
```

`-json` prints `{"activated": true, "reset_now": <bool>}`. The device
re-reads and re-verifies the whole staged image, then writes `MARK`. It
answers `TFW_ERR_BAD_STATE` (19) when no verified image is staged, when a trial
is running or its confirm is not yet settled, or when the image fails the
re-check; `TFW_ERR_RANGE` (11) for a mode other than 0 or 1;
`TFW_ERR_AUTH_REQUIRED` (17), on every tier, when no `OTA_AUTH` precedes it and
no activation is pending; and, on the element tier, the auth gate's status
outside an operator session. tfwctl prints `tfwctl: <error>` on stderr and
exits 1, as it does for a wrong argument (`usage: ota-activate [now]
--sig=<128 hex digits> or --sig-file=<path>`) and for
a missing signature (`ota-activate needs the row key's authorization, sent as
OTA_AUTH first: --sig=<128 hex digits> or --sig-file=<path>`).

The staged state lives in RAM. A board that resets when its port is opened
(the Mega 2560 over USB serial) has lost it by the time a separate
`ota-activate` connects, and answers `TFW_ERR_BAD_STATE`. Stage and activate on
one connection instead:

```sh
tfwctl <port> ota-stage --activate --sig-file=<sig> <image>       # stage, activate, then print OTA_STATUS
tfwctl <port> ota-stage --activate=now --sig-file=<sig> <image>   # stage, activate, reset now
activated; the device resets now
```

With `--activate=now` tfwctl sends nothing after `OTA_ACTIVATE`'s reply: the
device is resetting, so it does not read `OTA_STATUS`, and `-json` prints
`{"activated": true, "reset_now": true}`. A refusal at either step exits 1.

A board with one slot, the ATmega328P or ATmega32U4 with a stager, answers
`OTA_ACTIVATE` the same way, with the same re-check, the same `MARK` and the
same refusals. Neither board's store row is in `BOOT_SUPPORTED` (`mk/boot.mk`;
[engineering.md](engineering.md#open-and-met-items-1-to-14), items 1 and 2), so no supported tfw-boot of either
takes the staged image at the reset.

## At the next reset

After `ota-activate`, reset the board (`tfwctl reset`, or power); after
`ota-activate now` it resets itself. tfw-boot then:

1. reads `MARK` and checks the staged image again: trailer, board id, floor and
   SHA-256;
2. copies it into the secondary slot, checks it there with the full gate,
   signature included, and swaps it into the primary;
3. boots it once on trial.

A refused image is never swapped in, and the previous image keeps running. A
reset during the copy or the swap resumes it at the next boot.

The trial is confirmed only by `OTA_CONFIRM` (0x6E, [api.md](api.md)), which
the control plane sends to the running new image after attestation. tfwctl
sends it as `tfwctl <port> ota-confirm --sig-file=<sig>`: `OTA_AUTH` with the
row key's signature over the running image's measurement and version, then
`OTA_CONFIRM`, and it prints `confirmed; settled at the next reset`. An
`sdk/go` host calls `(*Device).OTAAuth(ctx, sig)`, then
`(*Device).OTAConfirm(ctx)` (`sdk/go/ota.go`). Without `OTA_AUTH` just before
it the device answers `TFW_ERR_AUTH_REQUIRED` (17). Without a confirm
the next reset after a trial swaps the previous image back and marks the
new one `FAILED`; the same staged image is not taken again. The states and
each case are in [architecture.md](architecture.md).

An image that tfw-boot's own serial session installed on the 2560 has the same
one trial, and `ota-info` and `ota-confirm` answer on it as they do on an image
that stages.

Nothing may reset the board between the start of the trial and the confirm.
Each `tfwctl` command opens the serial port anew, and on a board that resets
when DTR rises ([host-sdk/user.md](../host-sdk/user.md), "Boards that
auto-reset on open") that open is itself the reset that ends the trial:
`ota-confirm`, or an `ota-info` before it, then finds the previous image
swapped back. On such a board either

- keep one connection open from the install to the confirm, in an `sdk/go`
  host that sends both on it; or
- use a link that does not reset the board: DTR wired off, or Ethernet.

## The ESP32 floor

On the ESP32 boards layer 0 keeps the anti-rollback floor in flash, in the
`tfw_floor` partition (`partitions.csv` of `boards/esp32-qemu` and
`boards/esp32p4-poe`, offset `0x17000`, two 4 KB sectors), not in an eFuse.
Each sector holds one copy of a 7-byte record, and the floor is the higher
valid copy. Layer 0 refuses
to boot an image whose version is below it, and the application refuses it at
`OTA_ACTIVATE` and reports it in `OTA_INFO`'s `floor` field. Only layer 0 raises it: at the reset
after `ota-confirm`, when it verifies the confirm, it writes the new floor to
the stale copy and reads it back before it marks the image valid
([api.md](api.md), "ESP32: the session on `esp_ota`"). A trial reset without a confirm leaves it where
it was. A fully erased partition is floor 0. The first raise writes both copies,
the second after the first reads back, so from then on one copy that goes bad
leaves the floor in the other. If the floor was written but reading it back
fails twice, layer 0 logs `floor written, read-back failed` and resets with
the trial still open, and the next boot finishes it.

A power cut during the very first raise, on a board whose `tfw_floor` is
still erased, leaves one copy damaged and the other erased. That is read as
floor 0, as on a fresh board: no floor above 0 was ever in force, and layer 0
boots as before; the next confirmed round writes the floor again. A commit
never overwrites the only valid copy, so after the first raise has landed a
power cut always leaves a valid copy.

If both copies are damaged, the floor cannot be read: layer 0 refuses every
image, so the board boots nothing, and the application answers `OTA_ACTIVATE`
and `OTA_INFO` with `TFW_ERR_CRC`. One power cut cannot do this, since a commit
writes one copy at a time and reads it back before the next. Recover by a serial erase of `tfw_floor` on the board in
your hands:

```sh
esptool --chip esp32p4 --port $ESP_PORT erase-region 0x17000 0x2000
```

The floor is then 0 until the next confirmed round raises it. The erase lowers
the floor, which is why the software floor stops a remote downgrade only:
someone who can write the board's flash can do the same. The record is
unauthenticated plain flash: that includes code running in a compromised
application, since the ESP32 application has raw flash access, so a
compromised application can erase the record and get floor 0. The fuse floor
(`TFW_L0_FUSE_FLOOR`) is the real defence on production boards, and is decided per
board; a release raises it only when it is marked as closing a security hole
(`ESP_SECURE_VERSION`, [the ADR](adr-ota-image-format-and-trust.md), decision 5).

A release takes two numbers:

```sh
make esp32-build BOARD=<board> ESP_IMAGE_VERSION=<n> ESP_SECURE_VERSION=<m>
```

- `ESP_IMAGE_VERSION` is the trailer's version. It rises with every release,
  and the `tfw_floor` record follows it. A board takes a release at most 16
  above its record; one further on is refused at `OTA_ACTIVATE`, so step
  through a release between them.
- `ESP_SECURE_VERSION` (default 1) is the number the eFuse follows. Give the
  last release's number again. Raise it by one only for a release marked as
  closing a security hole: once a board with the fuse floor confirms it, the
  step has burned one of 16 bits for good, and no image with a lower number
  boots there again.

The build takes both as decimal digits with no leading zero, and refuses an
`ESP_IMAGE_VERSION` above 4294967295, the most the trailer holds, and an
`ESP_SECURE_VERSION` above 16 or above `ESP_IMAGE_VERSION`. A board with the
fuse floor also refuses a secure version above 16, at `OTA_ACTIVATE`.

`OTA_ACTIVATE` and `OTA_INFO` read the staged image only as far as it was
uploaded. Upload the whole file the build sealed, its signature sector
included. If a shorter upload passed `OTA_END`, `OTA_ACTIVATE` answers
`TFW_ERR_RANGE` wherever it was cut; send the whole file again. What
`OTA_INFO` answers for slot 1 depends on the cut:

| The upload ends | `OTA_INFO` answers |
|---|---|
| inside the image | `TFW_ERR_INTERNAL` |
| after the image, before the trailer's end | the image's `measurement`, and `image_version` 0 |
| after the trailer, before the file's end | the image's `measurement` and its `image_version` |

So a version from `OTA_INFO` does not say that the upload is whole.

A board with the fuse floor whose partition table has no `tfw_floor` has a
bootloader that wants the two numbers equal: give both the same value for it.

The v0.5.2-alpha bootloader wants them equal too, although its table has a
`tfw_floor`. The application cannot tell that bootloader from a later one, so
`OTA_ACTIVATE` does not refuse two different numbers there, and the bootloader
then refuses to boot the image. On a board with the fuse floor (the esp32c3
under QEMU is the only one), replace the bootloader before the first release
whose two numbers differ; until then give both the same value. An update over
OTA replaces the application only.

## Not covered here

- The ATmega328P and ATmega32U4 store rows, one slot with the previous image
  kept as `PREV` in the store: not in `BOOT_SUPPORTED` (`mk/boot.mk`,
  [architecture.md](architecture.md#the-328p-and-32u4-fallback-from-prev-52)).
- tfw-boot's own serial session (`BOOT_OTA=1`), which writes the secondary
  directly: see [architecture.md](architecture.md).
