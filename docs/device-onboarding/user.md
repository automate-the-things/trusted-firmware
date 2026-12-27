# Device onboarding — user guide

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-23
> Conflicts with this document are defects. Fix them here first.
>
> Decision status: DRAFT; this repository's side is on main. Issue: #53 · SPEC
> row: `device-onboarding` (in progress).
>
> The operator's path from a blank board to a device go-trusted-platform
> can enrol. Each step links the page that is normative for it.

See [`architecture.md`](architecture.md) for why the steps are in this order and
who owns each, [`api.md`](api.md) for what the device presents.

## What you need

- A board whose image carries `ATTEST_CSR`. Among the AVR boards those are the
  ATmega2560 and the ATmega328P with the ATECC608C element: the ATmega32U4
  profile turns `ATTEST_CSR` off
  ([which parts can enrol](../dice-attestation/architecture.md)). For Ethernet,
  a W5100 or W5500 shield ([what you need](../ethernet-transport/user.md#what-you-need)).
- An ISP programmer for fuses and lock bits, and a serial connection.
- `tfwprov` and `tfwctl`: `go build ./cmd/<name>` or `go run ./cmd/<name>` from
  `sdk/go` (`make sdk-build` only checks it compiles).

**Before step 1, record the part as it arrived.** Steps 1 and 2 write the
EEPROM and the fuses, and nothing in them keeps the factory state. Read every
fuse byte, the lock byte, the EEPROM and the flash over ISP before any write
([provisioning, before step 1](../device-provisioning/user.md#task-provision-a-new-part)):

```sh
avrdude -c <isp-prog> -p <part> -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h \
        -U lock:r:-:h -U eeprom:r:factory.eeprom.bin:r -U flash:r:factory.flash.bin:r
```

That factory record is what `make board-restore` puts back
([fuses and lock bits](../security/fuses-and-lockbits.md)); it is not the
provisioning record `device.json` below.

## 1. Bake the platform block and start the record

```sh
tfwprov --bake-eeprom --serial <16-byte hex> --operator-pubkey <64-byte hex> \
        --out platform.eep --record device.json
avrdude -c <prog> -p <part> -D -U eeprom:w:platform.eep:i
```

`device.json` holds `{"ueid": …}`: the serial as the device's UEID. Keep
the file: the same one goes to step 3. A record of another serial is refused,
never overwritten ([the provisioning record](../device-provisioning/cli.md#the-provisioning-record)).

## 2. Fuses and the provisioning image

Set the fuses with `avrdude`, then flash an image built with `PROVISION=1`
([full sequence](../device-provisioning/cli.md#full-sequence-including-the-parts-outside-tfwprov)).

## 3. Provision the element and join the key to the record

```sh
tfwprov --dry-run --config <your-template>.conf <port>
tfwprov --commit  --config <your-template>.conf --record device.json --yes-i-mean-it <port>
tfwprov --verify  --config <your-template>.conf --record device.json <port>
```

`--commit` is irreversible ([the guard](../device-provisioning/cli.md#the-irreversibility-guard)).
Commit only your own reviewed template, never
`sdk/go/templates/atecc608a-dice.conf`: its blocks and lock CRCs are
placeholders ([provisioning, step 5](../device-provisioning/user.md#task-provision-a-new-part)).
It generates the DeviceID key and adds it to the record as `cnf.jwk`; `--verify`
reads the key back and checks it against the record. The ATECC608C on the
MIKROE-6774 board ships locked, and `--commit` refuses it until the owner
rules on its slot map (T4 below).

## 4. The image key, the production image and the lock bits

Only after `--verify` passes, and while the provisioning image still runs,
write the image public key into element slot 2:

```sh
tfwprov --write-pubkey <image-key-file> --slot 2 <port>
```

`--commit` does not write it, the production image refuses the command, and
without the key `tfw-boot` starts no application
([provisioning, step 7](../device-provisioning/user.md#task-provision-a-new-part)).
Then `tfw-boot`, the signed production image and the lock bits, steps 8 and 9
there. The Ethernet image is `make firmware BOARD=atmega2560 CRYPTO=atecc608a
ETH=1`; it goes in sealed, over ISP, as step 8 there says
([build](../ethernet-transport/user.md#build)).

## 5. Write the network block

Over serial; the Ethernet link refuses `EEPROM_WRITE`. The element tier,
except the ATmega328P's, writes the block only in an operator auth session,
opened with the device serial and the private half of the operator key baked in
step 1. On the ATmega328P leave out `--serial` and `--operator-key`: its image
does not link that session and accepts the write without one.

```sh
tfwctl <port> netcfg set --mac <mac> --ip <a.b.c.d> --mask <a.b.c.d> \
    --gateway <a.b.c.d> --endpoint <a.b.c.d:port> \
    --serial <16-byte hex> --operator-key <key.pem>
tfwctl <port> netcfg get
```

`--dhcp` replaces `--ip`, `--mask` and `--gateway` in an image built with `DHCP=1`.

The endpoint is go-trusted-platform's device-facing address, taken from its
deployment. Flags: [tfwctl reference](../host-sdk/cli.md); the Ethernet side:
[ethernet-transport CLI](../ethernet-transport/cli.md).
`tfwprov --bake-netblock` writes the same block into the step 1 image instead.

## 6. Hand the record to go-trusted-platform

`device.json` is the device's identity: the registry entry is built from it,
from the bench, never from the enrolment path. Ingesting it is
go-trusted-platform's (go-trusted-platform#772); this repo has no tool that
does it. From then on the device dials the endpoint and go-trusted-platform
runs the enrolment ([steps 7–14](architecture.md#field-steps-714)).

To try an enrolment without a control plane, `make hw-enroll` runs go-xkms's
ACME client and server against the board in process
([hardware enrollment](../development/hardware-enrollment.md)).

## Open, and the owner's

- **T3 — the ATmega328P on hardware.** Its element image carries
  `ATTEST_CSR`; no Nano has yet run it or enrolled
  ([hardware enrollment](../development/hardware-enrollment.md)).
- **T4 — the ATECC608C slot map.** Step 3 on the pre-provisioned part waits on
  the owner's slot map
  ([slot-map ADR](../device-provisioning/adr-trustflex-608c-slot-map.md)).
