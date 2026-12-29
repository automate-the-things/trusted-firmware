# Device provisioning — architecture

> **Status: NORMATIVE** · Scope: trusted-firmware · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

Provisioning is what turns a blank part into a device with an identity: fuses
and lock bits on the MCU, the ATECC608A secure element's configuration and
locking or, on a part with no element, the eFuse key that is its UDS, and the
device serial. It happens once, on a bench or a jig, never over the network
and never from the production firmware.

The boards take the ATECC608C (MIKROE-6774 Click board), which ships
pre-provisioned with its zones already locked. Its
[slot map](#the-slot-map-of-the-pre-provisioned-atecc608c) is decided and not
built yet: `tfwprov --commit` refuses the part. Everything else on this page
describes a blank element or an eFuse-UDS part, except where it names the
pre-provisioned one.

See also: [`engineering.md`](engineering.md) (exported surface, invariants,
tests), [`cli.md`](cli.md) (`tfwprov` verbs and flags), [`api.md`](api.md)
(wire commands), [`user.md`](user.md) (the walkthrough).

## Component boundaries

| Component | Owns | Cannot |
|---|---|---|
| ISP programmer (`avrdude`) | fuses, lock bits, and flashing the `.eep` image `tfwprov` baked into EEPROM | touch the secure element |
| `tfwprov` (`sdk/go/cmd/tfwprov`) | drives the part's provisioning commands over the wire protocol: the ATECC608A's, including a P-256 public key into element slot 2 or 15 (`--write-pubkey`), or the one UDS burn of an eFuse-UDS part; writes the platform-block and network-block `.eep` images (`--bake-eeprom`, `--bake-netblock`) without touching a device | set an AVR's fuses, set lock bits, burn any eFuse but the UDS key the part draws itself, or write the platform-reserved EEPROM region on a device |
| `src/caps/provision.c` | the seven `PROV_*` command handlers (0x70-0x75 and `PROV_WRITE_PUBKEY`, 0x7B): the wire alone | exist in a production build — `TFW_FEATURE_PROVISION` defaults to 0 and the file is not compiled in |
| `src/caps/provision_atecc.c` | the backend those handlers call on an element part: the ATECC608A transactions | the same; the ESP32's `hmac-p256` tier links `src/caps/provision_uds.c` in its place ([`../esp32-p4/architecture.md`](../esp32-p4/architecture.md) §2.4), which answers `PROV_GENKEY` and `PROV_PUBKEY` and `UNSUPPORTED` to the rest |
| `sdk/go/provision.go` | typed host calls (`Device.Prov*`) over `sdk/go` | generate or read back any secret; the element refuses reading a never-readable slot |
| bench bake image (`make platform-bake`, `tools/platform-bake/`) | writing the one platform block `tfwprov --bake-eeprom` produced into `[0x000, 0x0C0)` on a bench part that still runs its stock serial bootloader | encode a block itself, overwrite a different valid block, write outside the region, run on a production part (`tfw-boot` takes signed images only and this image is never vendor-signed), set fuses or lock bits, or link into an application image (`make platform-bake-no-link-check`) |
| the provisioning template (`sdk/go/templates/*.conf`) | slot policy for the config zone | be interpreted by the firmware — the firmware writes the block it is given and has no opinion about policy |

Three independent mechanisms, three independent tools. None of them can undo
another's step, and none of them is gated behind a shared "provisioning mode" —
each enforces its own irreversibility separately (see below).

## Data flow

An AVR board with a secure element:

```
tfwprov --bake-eeprom [--bake-netblock]
                    -- writes the platform block (and the network block)
                       as one .eep image; touches no device
   |
avrdude: the .eep image into EEPROM, then fuses (BOOTRST, BOOTSZ, BODLEVEL and
                       EESAVE on, DWEN off)
   |
make PROVISION=1 flash: the provisioning application only
   |
tfwprov --dry-run   -- prints the plan, writes nothing
tfwprov --commit    -- writes config blocks, locks config zone,
                       generates the DeviceID key, seeds the UDS,
                       locks data zone            (--yes-i-mean-it required)
tfwprov --verify    -- reads the part back, compares against the template
tfwprov --write-pubkey <file> --slot 2|15
                    -- writes a P-256 public key into the image-signing
                       or secure-boot slot; needs the config zone locked
   |
make boot-flash     -- tfw-boot over ISP; the chip erase takes the
                       provisioning image, and EESAVE keeps the EEPROM
avrdude: the signed production application
   |
avrdude: lock bits (BLB1/LB mode 3, BLB0 unprogrammed), only now
   |
make lock-check     -- reads the lock byte back; refuses unless the profile's
                       BOOT_LOCK_PROGRAMMED bits read programmed
```

A part whose UDS is an eFuse key, on its provisioning image, has no template
and no zone to lock:

```
tfwprov --dry-run   -- reads whether the part holds a UDS, writes nothing
tfwprov --commit    -- the part draws its UDS and burns it, once, then
                       answers the DeviceID point    (--yes-i-mean-it required)
tfwprov --verify    -- reads the DeviceID point back
```

The part chooses the steps. `tfwprov` sends `PROV_INFO` first on every part;
the eFuse-UDS backend answers it `UNSUPPORTED`. So no flag names a tier,
and an operator cannot name the wrong one. A secure element whose older firmware
answers `UNSUPPORTED` gets these steps too. It never answers `NOT_PROVISIONED`,
without which nothing is burned, and what `tfwprov` prints names both parts
([the two tiers](cli.md#the-two-tiers)).

`tfwprov`'s modes (`--dry-run`, `--verify`, `--commit`, `--write-pubkey`, and
the bake modes `--bake-eeprom` and `--bake-netblock`) are described in full in
[`cli.md`](cli.md); the exact `--commit` sequence of each tier, matching
`runCommit` in `sdk/go/cmd/tfwprov/steps.go` and `runUDSCommit` in `uds.go`, is
in [`engineering.md`](engineering.md).

## The slot map of the pre-provisioned ATECC608C

Microchip locks this part's two zones, so there is no configuration to write and
no zone to lock. Each role takes a slot whose shipped policy fits it, and a lock
of that one slot takes the place of the data-zone lock:

| Role | Slot | Fixed by |
|---|---|---|
| DeviceID private key | 0, the key Microchip generated | the manufacturer |
| UDS | 6, seeded from the element's own random source and checked | a slot lock, irreversible |
| Image-signing public key | 15, written and checked | a slot lock, irreversible |
| Boot counter | counter 0 | — |

The slot numbers belong to the board's profile: the ATmega328P and the
ATmega2560, which carry the part, name slots 0, 6 and 15, and every other board
keeps 0, 1 and 2. The provisioning image gains two commands, a slot lock
(`0x7D`) and a configuration read (`0x7E`), and `tfwprov` a plan for the part.

None of that is built yet, and no real part has been read or locked:
[`engineering.md`](engineering.md#the-slot-map) lists what is left. The options
and the reasons are in
[the decision record](adr-trustflex-608c-slot-map.md#decision).

## Trust boundaries

- **Physical access is the assumption the whole model rests on.** There is no
  remote path to a fuse, a lock bit, a secure-element write or the UDS burn. A
  provisioning jig is on a bench with a wired connection, not a fielded device
  with a radio.
- **The host never holds the UDS.** `ProvSeedUDS` takes a slot and no key
  material — the ATECC608A's own TRNG makes the value, and it travels only
  between the element and the MCU over I2C, never the serial link, so a
  compromised provisioning station learns nothing it could use. An eFuse-UDS
  part draws the value from its own random source and burns it read-protected;
  `ProvGenKey` returns the public point only.
- **The device cannot prove its own provisioning state.** Anything a device
  reports about its own fuses or lock bits is something an attacker with code
  execution could also report. The provisioning record — held by the operator,
  outside this repo — is the authority; the device's job is only to prove it
  holds the key that record names.
- **Jig-only, by file selection, not a runtime flag.** `TFW_FEATURE_PROVISION`
  defaults to `0`; the Makefile excludes `src/caps/provision.c` and its backend
  from the object list and `src/core/commands.def` emits no dispatch entries for `0x70`–`0x75`
  and `0x7B` under `#if TFW_FEATURE_PROVISION`. A production part answers `TFW_ERR_UNKNOWN_CMD`
  to every provisioning command id, because there is no handler to answer with —
  not a disabled one. A device that could be re-provisioned over its own command
  channel would have no identity worth attesting to.

## Alternatives rejected

| Alternative | Rejected because |
|---|---|
| Allow `tfwprov --commit` to skip the summary CRC on lock | the ATECC608A accepts a no-CRC lock that writes without checking the zone holds what the caller believes; on a part with no erase and no reset that turns one transcription error into permanent scrap. The CRC is mandatory in both the firmware (`tfw_prov_cmd_lock`) and the SDK (`Device.ProvLock`). |
| Parse the template as YAML | a YAML library is a dependency, and `sdk/go`'s dependency list is load-bearing — it is imported by go-xkms and go-trusted-platform, so a module added here is added to both. The template format is five keys; a small hand-written parser (`sdk/go/cmd/tfwprov/template.go`) costs less than a third-party parser in every consumer's graph. |
| Generate the UDS on the host and write it to the slot | a UDS the host generated is a UDS the host has seen, and a provisioning station is exactly the machine an attacker would target to get it. `TFW_CMD_PROV_SEED_UDS` takes no key material by design. |
| Let the firmware decide slot policy | a policy encoded in C is not something anyone reads before locking a part. The template is the reviewable artefact; its hash belongs in the provisioning record. |
| A CDI-derived DeviceID by default | ties identity to the exact bootloader/application measurement, so any firmware update forces a new element and a new board. No build offers it. |

## What this deliberately does not do

- **No provisioning over the network.** Every write requires a physical serial
  connection to a device running a provisioning image.
- **No host-generated secrets.** The UDS comes from the element's own TRNG, or
  from the random source of the part that burns it, never from `tfwprov` or its
  operator.
- **No unlock, ever.** The ATECC608A's config and data zones have no erase, no
  reset, and no factory command once locked. A burned UDS key block is
  write-protected and cannot be replaced. See "Decommission" below and
  [`engineering.md`](engineering.md) for the irreversibility guard.
- **No secret readback.** `PROV_PUBKEY` and `ProvPubKey` return a public point
  only; there is no command that returns the contents of a never-readable slot.
- **No enrollment, no registry, no fleet policy.** Provisioning gives a device a
  key. Turning that key into a certificate (ACME `device-attest-01` with an EAB
  credential), enrolling the device, and fleet policy are go-trusted-platform's
  job, not this repo's — see that project's docs. A gap there is filed against
  that repo, never worked around here. The sequence from this bench to an
  enrolled device, with the owner of each step, is
  [`../device-onboarding/architecture.md`](../device-onboarding/architecture.md).

## Decommission

An ATECC608A's locked zones cannot be unlocked — there is no erase, no reset,
no factory command — and a burned UDS eFuse key cannot be erased.
Decommissioning therefore does not reclaim the part: the element stays locked
and stays with the board it was soldered to, and an eFuse-UDS part keeps its
UDS. The procedure is to revoke the DeviceID certificate and delete the registry record
(both in go-trusted-platform) and, where the MCU allows it, chip-erase the
part. This is written down so nobody plans around an unlock that does not
exist.
