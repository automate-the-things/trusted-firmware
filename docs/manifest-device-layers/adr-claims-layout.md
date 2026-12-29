# ADR: per-layer evidence on EAT, CoRIM and CoSWID

> **Status: NORMATIVE** · Scope: trusted-firmware (device and `sdk/go`), with go-xkms (the Verifier) · Last verified: 2026-12-27
> Conflicts with this document are defects. Fix them here first.

Decision: **ACCEPTED** for decisions 2, 3 and 4 and open
points 6, 7 and 8. go-xkms has published decision 1's profile; its revision 2
takes the `software-version` decision 2 writes. The go-xkms questions 2-5 are open in
go-xkms#2933. Row: `manifest-device-layers` (#1555).

The formats are fixed, and a home-made claims-set format
is rejected: evidence is EAT (RFC 9711, a CBOR claims set on the device);
reference values and endorsements are CoRIM (IETF RATS); firmware baseline
manifests are TCG RIM / CoSWID (RFC 9393); verification results are EAR;
build provenance is in-toto / SLSA.

## The question

Versions 1 and 2 of the claims set name one measurement: claim 273 holds one
`[258, CoSWID]` entry whose CoSWID has one evidence file, fs-name `"app"`,
holding the application's 32 bytes or, without an application, the
firmware's (`coswid` in `src/caps/uccs.c`). The row needs each layer
measured on its own and the hardware root's type and crypto tier known to
the Verifier. This ADR maps each of those onto registered EAT claims and
CoRIM / CoSWID structures, names the EAT profile, and works out the encoded
size against the writer's 255-byte cap.

Every claim key below is a registered one, from the IANA "CBOR Web Token
(CWT) Claims" registry (RFC 9711 section 10 registers the EAT claims there);
CoSWID keys are from RFC 9393's CoSWID Items registry; hash algorithms from
the IANA "Named Information Hash Algorithm" registry; content formats from
the IANA "CoAP Content-Formats" registry. The decided layout has no
private-use claim.

## Decisions

### 1. EAT profile: the one go-xkms publishes

The device declares its profile in **eat_profile** (CWT Claims registry key
265, RFC 9711 section 4.3.2).

No published profile fits as it stands. RFC 9711 section 6.3's Constrained
Device Standard Profile, as read here, expects the claims set signed as a
COSE_Sign1 CWT; this device's claims set is an unsigned claims set carried
inside its DICE alias certificate (extension `tcg-dice-UCCS-evidence`,
2.23.133.5.4.6) and signed by that certificate, and the profile does not fix
the measurement format or the layer names the Verifier must appraise. The
URI version 2 sends (below) names a profile nobody published.

Recommended: the device declares the profile go-xkms publishes for this
device family (`docs/dice-device-identity/eat-profile.md` in go-xkms, read here
at v0.70.25-alpha). A new device sends its
revision 2, the OID `1.3.6.1.4.1.29377.102.2`: 14 bytes as a claim
(`19 01 09 4A 2B 06 01 04 01 81 E5 41 66 02`) against the 58 of version 2's
URI (decision 4).

The device sends it once `xkms/go.mod` pins a go-xkms whose profile takes
`software-version` (13), which decision 2 writes and RFC 9393 section 2.4
requires. go-xkms v0.70.25-alpha still refuses it: with the claim added, each of
the three version-3 vectors is refused for field 13 alone, and each verifies
once field 13 is taken out. The item stays; the profile's revision 2 takes it
(go-xkms#2933).

Until then the claims set does not write eat_profile:
the version-3 encoder (`src/caps/uccs_v3.c`) leaves key 265 out. go-xkms
reads a set without the claim as version 1 or 2, so it does not appraise
version 3's layers. `sdk/go` tells version 3 apart by its oemid (258) and
hwmodel (259) beside measurements (273), and by its file per layer.

### 2. Per-layer measurements: measurements (273), one CoSWID, one evidence file per layer

Decided: **measurements** (key 273, RFC 9711 section 4.2.16) carries one
`measurements-format` entry, `[258, bstr .cbor concise-swid-tag]`, where 258
is `application/swid+cbor` in the CoAP Content-Formats registry: the shape
versions 1 and 2 already send. The CoSWID (RFC 9393 `concise-swid-tag`) keeps its required
items, `tag-id` (0), `tag-version` (12), `software-name` (1) and `entity`
(2) with `role` (33) `tag-creator`, adds `software-version` (13), the
image's version as text, which RFC 9393 section 2.4 requires of a tag that
is neither `corpus`, `patch` nor `supplemental` (the evidence tag is none of
them), and its `evidence` (3) item's `file`
(17) holds one `file-entry` per layer, each
`{hash (7): [1, h32], fs-name (24): name}`; hash algorithm 1 is `sha-256`
in the Named Information registry. RFC 9393 section 2.9.2 types `file` as
`one-or-more<file-entry>`, which section 2 defines as one bare entry or an
array of at least two: an image with one layer sends its `file-entry` bare,
an image with two or more sends the array, never an array of one.

Appraisal against CoRIM: the image's firmware baseline manifest is a CoSWID
with a `payload` (6) item listing the same files by the same fs-names and
digests, published as a TCG RIM or carried in a CoRIM `corim-map` as a
`concise-swid-tag`. The Verifier matches each evidence `file-entry` to the
payload `file-entry` of the same fs-name, the way RFC 9393 sets `evidence`
(what was observed) against `payload` (what the creator shipped). The
evidence CoSWID's `tag-id` equals the reference tag's, so the Verifier finds
the reference by it. Where a device's images are updated apart (`"s"` and `"fw"`
under TF-M), each image has a reference tag of its own that lists its own files:
RFC 9393 section 2.3 has a tag-id uniquely reference one software component. The
evidence is the same one CoSWID. Its `tag-id` and `software-version` are those of
the secure image, which writes it, and the Verifier matches `"fw"` to the
reference that lists it (the go-xkms profile, section 7). The same digests can equally be CoMID
`reference-triples` (`environment-map` with `class-map` naming the layer,
`measurement-map` with `digests`), if go-xkms prefers triples; that choice is
go-xkms's (open).

Compared:

| | measurements (273), one CoSWID, file per layer | submods (266), one submodule per layer |
|---|---|---|
| Cost per added layer (arithmetic) | 43 to 45 bytes (one `file-entry`) | about 97 bytes: a name, a claims-set map and a measurements claim with its own CoSWID (the four required CoSWID items are 36 bytes, plus an evidence file) |
| Cost of 3 layers (arithmetic) | 190 bytes for the whole measurements claim (decision 4) | about 290 bytes for three submodules, before the rest of the claims set |
| Appraisal | one evidence tag against one reference tag (TCG RIM / CoSWID), file by fs-name; or CoMID reference-triples per layer | each submodule is its own claims set to appraise; RFC 9711 section 4.2.18 meant for a separate attesting environment, which the layers are not (one firmware measures them all) |
| Fits the 255-byte cap | no, at 3 layers (decision 4) | no, at 2 layers |

Decided: **measurements (273)**. Submods stay for what they hold in
version 2: the security-event record's Detached Submodule Digest
(section 4.2.18.2).

Layer fs-names, short so each stays 2 to 4 bytes of text: `"boot"` (the
boot stage, only where it hands a measurement over, slice 5), `"fw"`,
`"app"`, `"s"` (TrustZone secure side), `"m7"` (the i.MX 95 co-processor),
`"ta"` (OP-TEE TA). No registry names firmware layers, so the names are
fixed in the go-xkms profile (decision 1), and the reference CoSWID uses the
same names. `"app"` means the application only: never the firmware's hash
(the fallback of versions 1 and 2 does not carry over; see the inventory below).

The layer set is a per-image constant (firmware always; application when
the image links one; the others where the board has them), so each image's
length is one constant and the certificate template still bakes its DER
lengths; a layer whose measurement is missing at run time is sent as 32 zero
bytes, which never matches a reference digest.

### 3. Hardware root type and crypto tier: oemid + hwmodel, tier in a CoRIM endorsement

Decided, registered claims first:

- **oemid** (key 258, RFC 9711 section 4.2.3) names the OEM: the IANA
  Private Enterprise Number 29377, the project's company's, as a CBOR
  unsigned integer (RFC 9711 allows oemid as an int PEN). It encodes as
  `19 72 C1`, 3 bytes, after its key `19 01 02`.
- **hwmodel** (key 259, RFC 9711 section 4.2.4) names the hardware model
  relative to oemid. A board built with a secure element and the same board
  without one are different hardware models, so the root type is part of
  the model: one hwmodel value per board and root (for example the AVR board
  with the ATECC608, the same board with the software root, the STM32H5
  with TrustZone). The value is a byte string the profile lists: go-xkms's
  EAT profile (`docs/dice-device-identity/eat-profile.md` section 3, in the
  go-xkms version `xkms/go.mod` pins) makes it 3 bytes, the board number
  (unsigned 16-bit, big-endian; 0 reserved) then the crypto tier, so the
  claim is `19 01 03 43 <b0> <b1> <tier>`. The board number is each board
  profile's `TFW_HWMODEL_BOARD`, not `TFW_BOARD_ID`.
- **The crypto tier is not a device claim.** It is a property of the model,
  so it is endorsed: a CoRIM `endorsed-triples` entry whose `environment-map`
  `class-map` carries the vendor and model (matching oemid and hwmodel) and
  whose `measurement-map` asserts the tier. CoRIM's `measurement-values-map`
  has no tier item, so go-xkms's CoRIM profile defines the tier value in its
  extension point there (open in go-xkms#2933). go-xkms reports the outcome
  in EAR, in the trustworthiness vector's `hardware` claim.
- The software root keeps the standard signal it already sends: DiceTcbInfo
  `flags` with `notSecure` set (TCG DICE, `src/caps/alias_tmpl_v1.c`).

hwversion (260, section 4.2.5) and dbgstat (263, section 4.2.9) are not
needed for the root type: hwversion is the board revision, and dbgstat
states debug status, which the firmware cannot read truthfully on every
platform (AVR fuses, for one). Either can be added later at 4 to 6 bytes.

No private-use claim is needed: oemid and hwmodel place the root, and the
tier lives at the Verifier side in a CoRIM endorsement.

Alternatives:

- An endorsement keyed by each device's instance (CoRIM `identity-triples`
  or `attest-key-triples` on the DeviceID key or the ueid): no bytes on the
  device, but one endorsement per device made at provisioning.
- A private-use claim with the `TFW_CRYPTO_*` number: refused,
  since oemid + hwmodel + an endorsement leave the standards a place for it.

### 4. The 255-byte cap: the layout does not fit; the cap widens

Arithmetic, not a measurement: CBOR head sizes per RFC 8949 (a key or length
under 24 is 1 byte, under 256 is 2, under 65536 is 3). A device with three
layers, `"boot"`, `"fw"`, `"app"`:

| Field | Bytes | How |
|---|---|---|
| map head (6 entries) | 1 | |
| eat_nonce (10) | 35 | key 1 + bstr head 2 + 32 |
| ueid (256) | 21 | key 3 + bstr head 1 + 17 (type byte and 16) |
| eat_profile (265), URI of 53 characters as version 2's | 58 | key 3 + tstr head 2 + 53 |
| oemid (258), PEN 29377 | 6 | key 3 (`19 01 02`) + uint 3 (`19 72 C1`) |
| hwmodel (259), 3 bytes | 7 | key 3 + bstr head 1 + 3 (`19 01 03 43 <b0> <b1> <tier>`) |
| measurements (273) wrapper | 10 | key 3 + array 1 + array 1 + content-format 258 3 + bstr head 2 |
| CoSWID map head, tag-id (16-byte UUID), software-name `"tfw"` | 24 | 1 + (1 + 1 + 16) + (1 + 1 + 3) |
| entity `{entity-name "tfw", role tag-creator}` | 11 | key 1 + map 1 + key 31 2 + 4 + key 33 2 + 1 |
| evidence, file array head | 4 | key 3 1 + map 1 + key 17 1 + array 1 (no array head for one layer: the entry is bare) |
| file `"boot"` | 45 | map 1 + key 7 1 + array 1 + alg 1 + bstr head 2 + 32 + key 24 2 + tstr 1 + 4 |
| file `"fw"` | 43 | as above with 2 characters |
| file `"app"` | 44 | as above with 3 characters |
| tag-version 0 | 2 | |
| software-version, e.g. `"0.5.1"` | 7 | key 1 + tstr head 1 + 5 (the image's version) |
| **Total** | **318** | measurements claim 190 of it (CoSWID 180) |

On `TFW_FEATURE_HSM` images submods (266) adds 43 bytes (key 3 + map 1 +
`"a6"` 3 + Detached Submodule Digest 36): 361. The version-3 encoder writes
it between hwmodel (259) and measurements (273), in key order; its `fw`+`app`
HSM set is 258 bytes (`TFWV_UCCS_V3_FW_APP_HSM`). With go-xkms's OID profile (14
bytes) the 3-layer set is 274: still over. The PEN oemid (6 bytes) is 14
bytes shorter than the rejected 16-byte random oemid (20). Even the
measurements claim and the freshness claims alone (1 + 35 + 21 + 190 = 247)
leave 8 bytes for the profile.

So the 255-byte cap cannot hold a standard 3-layer layout. The cap is this
repository's, not a standard's: the writer's length is a `uint8_t`
(`src/caps/uccs_v2.h`) and the certificate template's DER length heads are
one byte. Decided: the cap widens to a `uint16_t`
length and the DER heads take the `0x82` long form, for the new layout only.
The version-3 encoder writes through `tfw_writer16_t` (`src/core/writer16.h`),
bounded like the 8-bit writer: a write that does not fit stores nothing and
the overflow is sticky.
Versions 1 and 2 stay byte for byte as shipped; their migration is
go-xkms#2933's (open question 5).

## What goes where (the five formats)

| Format | Here |
|---|---|
| EAT (RFC 9711) | the device's claims set: eat_nonce, ueid, eat_profile, oemid, hwmodel, measurements, submods |
| CoSWID (RFC 9393) / TCG RIM | evidence tag on the device (decision 2); the image's reference tag with `payload`, made at build |
| CoRIM | the reference tag carried in a `corim-map`, and the tier endorsement (decision 3) |
| EAR | go-xkms's verdict, per layer and for the hardware |
| in-toto / SLSA | the build's provenance for the image whose digests the reference tag lists |

## Own format in the shipped claims sets

Versions 1 (`TFW_UCCS_LEN` 151) and 2 (`TFW_UCCS_V2_LEN` 252) as encoded by
`tfw_uccs_encode` (`src/caps/uccs.c`), `tfw_uccs_encode_v2`
(`src/caps/uccs_v2.c`) and `tfw_hsm_claims_encode` (`src/core/hsm_digest.c`),
carried in the alias certificate (`src/caps/alias_tmpl_v1.c` for version 1,
`src/caps/alias_tmpl_v2.c` for version 2).

| Field | Key | Version | Standard or own | Migrates to |
|---|---|---|---|---|
| Carrier: X.509 extension `tcg-dice-UCCS-evidence` | OID 2.23.133.5.4.6 | 1, 2 | standard (TCG DICE) | unchanged |
| DiceTcbInfo `flags`, `notSecure` on the software root | OID 2.23.133.5.4.1 | 1, 2 | standard (TCG DICE) | unchanged |
| eat_nonce, 32 bytes | 10 | 1, 2 | standard (RFC 9711 section 4.1) | unchanged |
| ueid, type 0x01 random | 256 | 1, 2 | standard (RFC 9711 section 4.2.1) | unchanged |
| measurements, one `[258, CoSWID]` | 273 | 1, 2 | standard (RFC 9711 section 4.2.16) | unchanged, one file per layer |
| CoSWID tag-id, one fixed 16-byte value for every image | CoSWID 0 | 1, 2 | **own convention** in a standard item: it names no published reference tag | the tag-id of the image's reference CoSWID (TCG RIM / CoRIM) |
| CoSWID software-name `"tfw"` | CoSWID 1 | 1, 2 | standard | unchanged |
| CoSWID entity `"tfw"`, role tag-creator | CoSWID 2, 31, 33 | 1, 2 | standard | unchanged |
| CoSWID evidence file hash `[1, h32]` | CoSWID 3, 17, 7 | 1, 2 | standard (RFC 9393, Named Information sha-256) | unchanged |
| CoSWID fs-name `"app"`, holding the application's hash or, without one, the firmware's | CoSWID 24 | 1, 2 | **own convention** in a standard item: one name for two different things | `"fw"` and `"app"` files, names fixed in the go-xkms profile |
| CoSWID tag-version 0 | CoSWID 12 | 1, 2 | standard | unchanged |
| eat_profile value `https://github.com/jeremyhahn/trusted-firmware/uccs/2`, its last digit the claims-set version | 265 | 2 | **own format**: an unpublished profile of ours, at a path that does not resolve | the go-xkms profile (decision 1) |
| submods | 266 | 2 | standard (RFC 9711 section 4.2.18) | unchanged |
| submodule name `"a6"` | text key in submods | 2 | **own format** (RFC 9711 leaves names to the profile; ours is unpublished) | the name the go-xkms profile fixes |
| Detached Submodule Digest `[-16, h32]` | in submods | 2 | standard (RFC 9711 section 4.2.18.2, COSE alg -16 SHA-256) | unchanged |
| security-event record claim | -71765 (private use, go-xkms `securityevent` ClaimKey) | 2 | **own format** (the record behind the digest) | open in go-xkms#2933: no EAT or CoRIM structure holds an event log, so a private-use claim stays only if the profile defines it and says why |
| record map: count, dropped, entries | 1, 2, 3 inside -71765 | 2 | **own format** | defined in the go-xkms profile, or replaced with -71765 |
| record entry: at, kind, what, result | 1, 2, 3, 4 per entry | 2 | **own format** | as the record map |

Count: **7 own fields**, 5 own format (the eat_profile value, the `"a6"`
name, the -71765 record claim, its map keys, its entry keys; all version 2)
and 2 own conventions inside standard CoSWID items (the fixed tag-id and
the two-meaning `"app"` fs-name; versions 1 and 2). Version 1 has no
own-format field, only the two conventions. Everything else is a registered
claim or item used as its standard says.

## Effect on the code

The version-3 encoder (`src/caps/uccs_v3.c`, under `ALIAS_UCCS_V3=1`) writes
the layout above without eat_profile, with the widened writer and template
lengths, and one vector per layer set (`fw`, and `fw`+`app`). An `HSM=1` image's
set carries submods too, and each layer set has a second vector with them.
Each DER head around the claims set takes the shortest form for its length, `81`
or `82`. The mint fills `"fw"`, `"app"`, oemid and hwmodel. An image that links
no application has no `"app"` entry; an application that supplies no evidence is
sent as 32 zero bytes. `make coswid-ref` writes the reference CoSWID, with the
evidence's tag-id. `sdk/go` decodes the set with `DeviceLayers`.

No set carries `"boot"`, because no platform hands the boot stage's hash over.
eat_profile, `"s"` and the builds version 3 refuses are still to do; see
[engineering.md](engineering.md#what-is-left).

## Open questions (go-xkms#2933)

1. Closed: the profile's identifier is the OID `1.3.6.1.4.1.29377.102.2`
   (decision 1).
2. go-xkms: per-layer reference values as a CoSWID `payload` tag (TCG RIM)
   or as CoMID `reference-triples`; the layer fs-names.
3. go-xkms: the tier's encoding in a CoRIM endorsement extension, and the
   class-map match against oemid and hwmodel.
4. go-xkms: the EAR it returns (per-layer submods, `hardware` claim).
5. go-xkms: the migration of versions 1 and 2 (table above), and whether the
   security-event record stays a private-use claim.
6. Closed: oemid is the IANA Private Enterprise
   Number 29377, a CBOR unsigned integer.
7. Closed: the cap widens to a `uint16_t` length, for
   the new layout only (decision 4).
8. Closed: `software-version` (13) stays in the evidence CoSWID. RFC 9393
   section 2.4 requires it of this tag, so the profile takes the item and a
   Verifier holds it to the reference CoSWID's (go-xkms#2933). eat_profile
   lands with the go-xkms release that does.
