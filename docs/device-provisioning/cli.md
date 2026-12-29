# Device provisioning — CLI

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

`tfwprov` (`sdk/go/cmd/tfwprov`) is the only tool in this repo that drives a
part's provisioning commands, plus one unrelated mode that bakes the
platform-reserved EEPROM block into a file. It provisions two tiers with the
same three modes: a part with a secure element (the ATECC608A), and a part
whose UDS is an eFuse key it burns itself (the ESP32's `hmac-p256` tier). The
part says which it is, and `tfwprov` prints it; no flag selects a tier. See
[`architecture.md`](architecture.md) for why the wire modes are three rather
than one, and [`engineering.md`](engineering.md) for the exact `--commit`
sequence on each tier.

## Synopsis

```
# a secure-element part
tfwprov --dry-run --config <file> [flags] <port>
tfwprov --commit --yes-i-mean-it --config <file> [--record <file>] [flags] <port>
tfwprov --verify --config <file> [--record <file>] [flags] <port>
# an eFuse-UDS part
tfwprov --dry-run [flags] <port>
tfwprov --commit --yes-i-mean-it [--record <file>] [flags] <port>
tfwprov --verify [--record <file>] [flags] <port>
# the other modes
tfwprov --bake-eeprom --serial <hex> --out <file> [--record <file>] [flags]  # no port, no element
tfwprov --bake-netblock --mac <mac> --ip <a.b.c.d/n> --gateway <a.b.c.d> \
        --endpoint <a.b.c.d:port> --out <file>             # no port, no element
tfwprov --bake-netblock --mac <mac> --dhcp --endpoint <a.b.c.d:port> --out <file>
tfwprov --write-pubkey <file> --slot <n> [--baud <n>] [--timeout <d>] <port>   # one slot, no template
```

Exactly one of `--dry-run`, `--verify`, `--commit`, `--write-pubkey`, or the
bake modes (`--bake-eeprom`, `--bake-netblock`, or both) is required. The first
four take exactly one positional argument, the serial port; the bake modes take
none.

Every flag goes before the port. `tfwprov` parses with Go's `flag` package,
which stops at the first argument that is not a flag, so a flag after the port
is a second positional argument and nothing is written (see
[exit behavior](#exit-behavior)). `-flag` and `--flag` are the same flag; this
page writes `--flag`. Every flag, its default, what it requires and what it
refuses is also in [the host SDK CLI reference](../host-sdk/cli.md#tfwprov--provisioning-with-a-guard).

## Flags

| Flag | Default | Meaning |
|---|---|---|
| `--dry-run` | `false` | print the plan; write nothing |
| `--verify` | `false` | read back what the part holds and check it; writes nothing |
| `--commit` | `false` | provision the part: write the template and lock the element, or burn the UDS eFuse key. **Irreversible.** Requires `--yes-i-mean-it` |
| `--bake-eeprom` | `false` | write a platform-block `.eep` image. Opens no port, touches no element; its own mode, not combinable with the three above |
| `--yes-i-mean-it` | `false` | required by `--commit`; the flag that cannot be typed by accident. Refused with `--bake-eeprom`/`--bake-netblock` |
| `--config` | `""` | path to the provisioning template. Required by `--dry-run`/`--verify`/`--commit` on a secure-element part, refused by them on an eFuse-UDS part ([by tier](#the-two-tiers)). Refused with `--bake-eeprom`/`--bake-netblock` |
| `--baud` | `115200` | serial baud rate (`serialport.DefaultBaud`). Refused with `--bake-eeprom`/`--bake-netblock` |
| `--timeout` | `30s` | how long to wait for a reply. Refused with `--bake-eeprom`/`--bake-netblock` |
| `--force` | `false` | **refused**, not an alias. `tfwprov` exits with an error naming `--yes-i-mean-it` instead of accepting it |
| `--serial` | `""` | `--bake-eeprom`: the 16-byte device serial, hex; required. All zero, the unprovisioned sentinel, is refused |
| `--pubkey-hash` | `""` | `--bake-eeprom`: SHA-256 of the bootloader's Ed25519 pubkey, hex. Ignored on the element tier; load-bearing on `BOOT_SIG=ed25519-donna` builds — omitting it there bakes an all-zero hash and prints a warning, and `tfw-boot` will refuse every image until the real one is set. An explicit all-zero value is refused |
| `--operator-pubkey` | `""` | `--bake-eeprom`: 64-byte P-256 operator public key (X‖Y), hex — the `AUTH_CHALLENGE`/`AUTH_RESPONSE` session's trust anchor, read only by an image that links the session (not the ATmega328P's). A point off P-256 is refused. Omitting it bakes an all-zero key and prints a warning: `AUTH_RESPONSE` will refuse every attempt until the real key is set |
| `--out` | `""` | `--bake-eeprom`/`--bake-netblock`: the `.eep` file to write |
| `--record` | `""` | the [provisioning record](#the-provisioning-record), a JSON file. `--bake-eeprom` starts it with the serial; `--commit` and `--verify` join the DeviceID point to it. Refused with `--dry-run`, and with `--bake-netblock` alone (the network block is not part of the record) |
| `--bake-netblock` | `false` | write the Ethernet network block (`sdk/go/netcfg.go`, layout in [../ethernet-transport/api.md](../ethernet-transport/api.md)) as an `.eep` image at `[0x140, 0x160)` (`NetConfigAddr`, which is `EEPROMReservedEnd`), encoded by `NetConfig.MarshalBinary`. Opens no port. With `--bake-eeprom` too, one file of both blocks in two runs, `[0x000, 0x0C0)` and `[0x140, 0x160)`; the gap between them is left as the part holds it (`writeBakedImage`, `sdk/go/cmd/tfwprov/eeprom.go`) |
| `--mac` | `""` | `--bake-netblock`: the device's MAC, `aa:bb:cc:dd:ee:ff`; unicast |
| `--ip` | `""` | `--bake-netblock`: the device's IPv4 address, `a.b.c.d/prefix`, or `a.b.c.d` with `--mask` |
| `--mask` | `""` | `--bake-netblock`: the netmask, `a.b.c.d`, contiguous. Refused together with a `/prefix` on `--ip` |
| `--gateway` | `""` | `--bake-netblock`: the gateway, required; `0.0.0.0` for none |
| `--endpoint` | `""` | `--bake-netblock`: the host the device connects to, `a.b.c.d:port`; not `0.0.0.0`, not port 0 |
| `--dhcp` | `false` | `--bake-netblock`: set flags bit 0, so a `DHCP=1` build leases the address, mask and gateway; bytes 12–23 are written zero. Refused beside `--ip`, `--mask` or `--gateway`; `--mac` and `--endpoint` are still required |
| `--write-pubkey` | `""` | write a P-256 public key into an element slot through `PROV_WRITE_PUBKEY` ([api](api.md#prov_write_pubkey)). The file is the raw 64-byte X‖Y or a PEM `PUBLIC KEY` (a SubjectPublicKeyInfo, RFC 5480) holding a P-256 key; anything else — a private key, another PEM type, another algorithm or curve, a point off P-256, a second block — is refused naming why, before the port opens. Sends X, then Y, and exits 1 unless the slot reads back as the key. Its own mode: takes `--slot`, `--baud` and `--timeout` and refuses every other flag by name |
| `--slot` | `-1` (none) | `--write-pubkey`: the slot, `2` (the boot image-signing key) or `15` (the TrustFLEX secure-boot key); any other is refused before the port opens |

A flag given an empty value is refused in every mode, as soon as the flags are
parsed: `--config "$TEMPLATE"` with the variable unset ends with
`--config was given an empty value: give it one, or leave the flag out`, and
never runs as if the flag were absent. An empty default in the table is the
flag left out.

A flag of one bake mode given without that mode is refused, never ignored:
`--serial` without `--bake-eeprom`, or `--mac` or `--dhcp` without `--bake-netblock`.
A wire flag beside a bake mode is refused the same way: `--config`, `--yes-i-mean-it`,
`--baud` or `--timeout` with `--bake-eeprom` or `--bake-netblock`
(`--config does not combine with --bake-eeprom, which opens no port and reads no template`).
A bake opens no port and reads no template, so a record it starts never looks template-checked.
`--slot` without `--write-pubkey` is refused the same way.

`--write-pubkey` needs a part whose config zone is locked: the element takes no
data-zone write before it (`BAD_STATE`), and none into a slot whose SlotLocked
bit is clear (`PROTECTED_REGION`). The slot stays writable until it is
slot-locked, so a second `--write-pubkey` replaces the first. It reads no
template.

After a failed write or read-back the slot's content is unknown, and the error
says so. `BAD_STATE` and `PROTECTED_REGION` are the exceptions: the part answers
them before it writes any of the half it was sent. Y is sent only after the slot
has read back the new X, so if that half was Y, the slot holds the new X beside
its old Y. A read-back that succeeds and differs from what was sent is an error
that says what the slot holds; when it is X that differs, the run ends there and
sends no Y.

`UNSUPPORTED` to the write comes from either of two parts: one whose UDS is an
eFuse key, which has no public-key slots, or a secure element that reports an
execution error of its own. `--write-pubkey` then sends `PROV_INFO`, which it
sends in no other case, to tell them apart:

| `PROV_INFO` answers | The error names |
|---|---|
| the element's state | the secure element |
| `UNSUPPORTED` | both: an eFuse-UDS part, or an element with older firmware |
| anything else | neither: the part's tier could not be read |

## The two tiers

Every invocation of `--dry-run`/`--verify`/`--commit` first calls `ProvInfo`,
which writes nothing on any part. The answer names the tier, and the first line
of the output prints it:

| | Secure element | eFuse UDS |
|---|---|---|
| `ProvInfo` answers | the element's revision, serial and lock state, which are printed | `UNSUPPORTED` |
| First line printed | `tier      secure element` | `tier      eFuse UDS, or a secure element whose older firmware answers UNSUPPORTED` |
| `--config` | required | refused: the part has no config zone to check against a template |
| `--record` | `--commit`, `--verify` | `--commit`, `--verify` |
| `--yes-i-mean-it` | required by `--commit` | required by `--commit` |
| `--baud`, `--timeout` | taken | taken |
| `--write-pubkey`, `--slot` | slot 2 or 15 | refused by the part, which has no such slot |

A missing `--config` on a secure-element part, and a `--config` given for an
eFuse-UDS part, each end the run right after `ProvInfo`, with an error that
names the tier; nothing else is sent. A template that does not load is refused
before the port opens, whichever the part. `--bake-eeprom` opens no port and
makes no `ProvInfo` call.

A secure element whose older firmware passes the element's own error through
`PROV_INFO` answers `UNSUPPORTED` too, so the first line and the refusal of
`--config` name both parts. `tfwprov` then runs the eFuse-UDS steps, whose burn
is sent only to a part that answers `NOT_PROVISIONED`. If the part has a secure
element, stop and flash a current `PROVISION=1` image.

Such an element can answer with the point of the key in its DeviceID slot, so a
point does not prove a UDS. Where a mode reports one, it says that the part holds
a DeviceID key and names both parts. A part that answers `NOT_PROVISIONED` is an
eFuse-UDS part, and only there does the output speak of the UDS alone.

## The irreversibility guard

`--commit` is the only mode that locks the element or burns the UDS eFuse key,
and it is deliberately hard to invoke by accident:

- it requires `--yes-i-mean-it` in the same invocation, or `tfwprov` refuses
  before opening the port
- `--force`, the flag typed from muscle memory on other tools, is explicitly
  rejected rather than accepted as a synonym
- on a secure element, the underlying `ProvLock` call refuses a zero summary
  CRC, so even a successful `--commit` cannot lock a zone without the element
  itself checking the zone's contents against the template first
- on an eFuse-UDS part, the burn is sent only after the part has said that it
  holds no UDS, and at most once in a run, whatever its answer

Run `--commit` on a spare part before a real one. That is the documented
procedure, not a precaution.

## Verbs, in the progression they are meant to be used

### 1. `--dry-run` — plan, write nothing

```sh
tfwprov --dry-run --config <your-template>.conf <port>   # secure element
tfwprov --dry-run <port>                                 # eFuse UDS
```

Prints every config block the template would write, the two lock steps marked
`IRREVERSIBLE`, and the key-generation and UDS-seeding steps — plus a note if
the part's config or data zone is already locked, since that changes what
`--commit` will do. With only the config zone locked, the note also says that
the commit makes a new DeviceID key (below).

On an eFuse-UDS part that holds no UDS, the plan is the one burn, marked
`IRREVERSIBLE`. On a part that answers with a DeviceID point, the plan is that
point and a note that `--commit` will refuse the part.

### 2. `--commit` — write, irreversible

```sh
# IRREVERSIBLE on either tier; spare part first
tfwprov --commit --yes-i-mean-it --config <your-template>.conf <port>   # secure element
tfwprov --commit --yes-i-mean-it <port>                                 # eFuse UDS
```

Performs the sequence in [`engineering.md`](engineering.md): write config
blocks, lock config zone, generate the DeviceID key, seed the UDS, lock data
zone. Prints the DeviceID public key at the end. With `--record`, it also joins
that key to the record; without it, record the printed key yourself. The
provisioning record is the authority on this device's identity, not the
device itself. Commit only your own reviewed template, never `sdk/go/templates/atecc608a-dice.conf`: its blocks and lock CRCs are placeholders
([user guide, step 5](user.md#task-provision-a-new-part)).

A commit that stopped after the config lock can be run again: the config steps
are skipped, and the key generation, the UDS seeding and the data lock run. The
new DeviceID key replaces any key the unfinished run made, so a `deviceid` that
run printed is no longer the part's; keep the one printed by the run that
finishes. The first line of the commit's steps says so. `tfwprov` cannot tell
whether an earlier run made a key or seeded the UDS, so it says the same for
every part whose config zone alone is locked.

On an eFuse-UDS part it burns the UDS key, which the part draws from its own
random source, and prints the DeviceID public key derived from it. A part that
already holds a DeviceID key is refused before the burn, and the error gives its
point. The burn is never sent twice. When its reply is lost or is an error,
`tfwprov` reads the part once more:

| The part then | The run |
|---|---|
| returns a point | succeeds with that point: the burn took |
| reports no UDS | fails with the burn's error |
| gives no clear answer | fails, and says to read the part with `--dry-run` before anything else. If that shows a DeviceID key, the burn took, and `--verify --record <file>` joins its point to the record |

### 3. `--verify` — read back and compare

```sh
tfwprov --verify --config <your-template>.conf <port>   # secure element
tfwprov --verify <port>                                 # eFuse UDS
```

Confirms both zones are locked, confirms the DeviceID slot holds a non-zero
key, and reads back the public key. It cannot check the config blocks
themselves once the config zone is locked — the element does not return a
locked config zone's contents — and says so explicitly in its output rather
than reporting a weaker pass as a clean one.

On an eFuse-UDS part it confirms that the part holds a DeviceID key whose point
is on P-256, and prints the point. A part with no UDS fails. The UDS itself is
unreadable, to `tfwprov` as to the firmware.

## The provisioning record

`--record <file>` writes the pair the device registry anchors enrolment in
([onboarding step 4](../device-onboarding/architecture.md)): the serial
`--bake-eeprom` wrote, joined to the DeviceID point `--commit` generated. The
two halves come from two runs, so the same file is passed to both. The record
is a JSON claims set of two registered claims:

| Member | Standard | Value |
|---|---|---|
| `ueid` | RFC 9711 §4.2.1 (EAT UEID), base64url as a JSON bstr per §7.2.2 | type byte `0x01` (RAND), then the 16-byte serial: the DeviceID field the device's own evidence carries |
| `cnf.jwk` | RFC 7800 §3.2 (confirmation claim), RFC 7517 (JWK) | the DeviceID public key: `kty` `EC`, `crv` `P-256`, `x`, `y`, per RFC 7518 §6.2.1 |

No RFC 7638 thumbprint is carried; the SDK computes none. The registry's hex
UEID and DER SPKI are re-encodings of these two members, and that is
go-trusted-platform's. An example, from test values only (the serial
`000102…0f` and the P-256 base point):

```json
{
  "ueid": "AQABAgMEBQYHCAkKCwwNDg8",
  "cnf": {
    "jwk": {
      "kty": "EC",
      "crv": "P-256",
      "x": "axfR8uEsQkf4vOblY6RA8ncDfYEt6zOg9KE5RdiYwpY",
      "y": "T-NC4v4af5uO5-tKfA-eFivOM1drMV7Oy7ZAaDe_UfU"
    }
  }
}
```

One record is one device, and `tfwprov` never overwrites one device's record
with another's:

- `--bake-eeprom` writes `{"ueid": …}` if the file is absent. It leaves a
  record of the same serial as it is, and refuses one of another serial before
  it writes the image.
- `--commit` refuses, before it writes anything to the part, when the record is
  missing or already holds a point: a new key would not be that device's. A
  failed commit leaves the record unchanged.
- `--commit` and `--verify` add `cnf` and leave a record that already holds the
  same point as it is. They refuse a different point: that part is another
  device.
- A file that is not a record is refused, never rewritten: an unknown member,
  bytes after the record's object, a `ueid` of another shape, or a `cnf.jwk`
  that is not a P-256 point. The one member of ours a reader takes is
  `version`: version 1 is written without it, and any other version is refused
  (`recordVersion`, `sdk/go/cmd/tfwprov/record.go`).
- The file is replaced whole, through a rename in its own directory.

`tfwprov` cannot check on the device that the part it commits is the board
whose serial the record holds. It does not read the platform block, and a build
with the operator session (`TFW_FEATURE_AUTH_SESSION`) refuses that read until
the session is open. So the join rests on the operator passing the same file to
both runs.

## Exit behavior

A flag `tfwprov` does not know or a flag value that does not parse, none or
more than one of `--dry-run`, `--verify` and `--commit` (with no bake mode and
no `--write-pubkey` or `--slot`), or other than one positional argument to them
prints the usage text to stderr and exits 2. A flag after the port is that last
case. `-h` or `--help` prints the usage and exits 0. Every other failure — including a `--commit` attempted without
`--yes-i-mean-it`, a `--config` missing on a secure-element part or given for
an eFuse-UDS part, a bake mode beside a wire mode, and
every refusal on this page, and a `--write-pubkey` or bake mode given the wrong
number of positional arguments — prints `tfwprov: <error>` to stderr and exits
1. A `ProvInfo` failure at startup, other than the `UNSUPPORTED` that selects
the eFuse-UDS steps, is reported with a
hint: `(is this device running a PROVISION=1 image?)`, since an unknown-command
error against a production image is the most common cause by far.

## Full sequence, including the parts outside `tfwprov`

This is the sequence of an AVR board with a secure element; an eFuse-UDS part
has its own task in [`user.md`](user.md#task-provision-an-efuse-uds-part).
The bake modes touch a file, never a device; every other mode here only
ever touches the secure element. Fuses and lock bits are set with `avrdude`,
outside this tool, and always in this order relative to it:

In the `avrdude` lines `-P <port>` is the ISP programmer's port (`usb` for a
USBasp), not the serial port `tfwprov` takes.

```sh
# 0. Before any write, record the part as it arrived (user.md, "Before step 1").
avrdude -c <prog> -P <port> -p <part> -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h \
        -U lock:r:-:h -U eeprom:r:factory.eeprom.bin:r -U flash:r:factory.flash.bin:r

# 1. Bake the platform-reserved EEPROM block and flash it, before anything else.
#    An Ethernet (ETH=1) board takes its network block in the same image:
#    add --bake-netblock and its flags for one file of two runs, [0x000, 0x0C0)
#    and [0x140, 0x160); the gap between them is left as the part holds it.
tfwprov --bake-eeprom --serial <16-byte hex> \
       --operator-pubkey <64-byte hex, element tier> \
       [--bake-netblock --mac <mac> --ip <a.b.c.d/n> --gateway <a.b.c.d> \
        --endpoint <a.b.c.d:port>] \
       --out platform.eep --record device.json
avrdude -c <prog> -P <port> -p <part> -D -U eeprom:w:platform.eep:i
#    On a BENCH part with no ISP programmer, still running its stock serial
#    bootloader, the bench bake image writes the same tfwprov block instead
#    (never a production part; fuses and lock bits stay on ISP):
#      make platform-bake       BOARD=<board> SERIAL=<16-byte hex>
#      make platform-bake-flash BOARD=<board> SERIAL=<16-byte hex> AVRDUDE_PORT=<dev>

# 2. Fuses, EESAVE programmed.
avrdude -c <prog> -P <port> -p <part> -U lfuse:w:...:m -U hfuse:w:...:m -U efuse:w:...:m

# 3. Flash a PROVISIONING image (TFW_FEATURE_PROVISION=1).
make BOARD=atmega328p CRYPTO=atecc608a PROVISION=1 firmware
make BOARD=atmega328p CRYPTO=atecc608a PROVISION=1 flash

# 4-6. tfwprov, as above: --dry-run, then --commit, then --verify; pass
#      --record device.json to --commit to join the DeviceID point.

# 7. The image public key into element slot 2, while the provisioning image
#    still runs (--commit does not write it; the production image refuses it).
tfwprov --write-pubkey <image-key-file> --slot 2 <port>

# 8. tfw-boot over ISP (its chip erase takes the provisioning image), then the
#    signed production application over ISP into the blank region. The
#    provisioning image never ships.
make boot-flash BOARD=atmega328p BOOT_TIER=atecc608a BOOT_MEASURE=atecc608a \
     BOOT_SIG=atecc608a BOOT_OTA=0 ISP_PROG=usbasp ISP_PORT=usb
make image-tbs  BOARD=atmega328p CRYPTO=atecc608a IMAGE_VERSION=<n>
make image-seal BOARD=atmega328p CRYPTO=atecc608a IMAGE_SIG=<file>
avrdude -c <prog> -P <port> -p m328p -D -U flash:w:<image>.region:r

# 9. Lock bits last, only after --verify passes and the production
#    application is written; then make lock-check BOARD=<board>.
avrdude -c <prog> -P <port> -p <part> -U lock:w:0x0C:m
make lock-check BOARD=atmega328p
```

See [`user.md`](user.md) for the task-oriented walkthrough of this sequence.
