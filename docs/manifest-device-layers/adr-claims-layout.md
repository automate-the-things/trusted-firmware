# ADR: per-layer claims-set layout and the root type

> **Status: PROPOSED** · Row: `manifest-device-layers` (#1555) · Scope:
> trusted-firmware (device and `sdk/go`) · Last verified: 2026-12-12, against
> `src/caps/uccs.h`, `src/caps/uccs.c`, `src/caps/uccs_v2.h`,
> `include/tfw/types.h` and `sdk/go/appevidence.go`
>
> Nothing in the code changes until the owner rules. Each decision below
> answers one open question of [engineering.md](engineering.md#open-questions-for-the-owner)
> with a recommendation and its alternatives. go-xkms's
> `hardware-root-endorsement` row consumes the result and should concur
> before slice 2 starts.

## The question

The claims set names one measurement today: claim 273 holds one
`[258, CoSWID]` entry whose CoSWID has one evidence file, fs-name `"app"`,
holding the application's 32 bytes or, without an application, the
firmware's (`coswid` in `src/caps/uccs.c`). The row needs each layer named
with its own measurement and the type of the hardware root in the set. This
ADR picks the version, the shape of the layers, their names, the root-type
claim, the boot-stage source and the fixed widths.

## The constraint that decides the version

Version 2 is `TFW_UCCS_V2_LEN` 252 bytes and must stay at or under 255,
because the writer's cap is a `uint8_t` (`src/caps/uccs_v2.h`). One more
layer costs about 44 bytes as an evidence file (below), and the root type
about 6. Version 2 plus one layer and the root type is about 302 bytes: it
does not fit. Version 1 has room but no eat_profile, so a Verifier cannot
tell a changed version 1 from the old one.

## Decisions (recommended)

### 1. Version: a new version 3

Recommended: claims-set version 3, `TFW_UCCS_VERSION` 3 with the eat_profile
URI's last character moving with it (as version 2's header requires), its own
translation unit (`src/caps/uccs_v3.c`), its own certificate template and
vectors. Versions 1 and 2 stay byte for byte as they are, pinned by
`TFWV_UCCS` and `TFWV_UCCS_V2`, so a released Verifier keeps working.

Version 3 carries version 1's claims, eat_profile (265), the layers in claim
273, the root-type claim, and, on `TFW_FEATURE_HSM` images only, submods (266)
with `"a6"` as in version 2.

The writer's length cap and the certificate template's DER length heads grow
to two bytes for version 3 only (a length over 255 needs the `0x82` long
form).

Alternatives:

- An additive change to version 2: refused by the 255-byte cap above, unless
  the cap widens for version 2 too, which changes a released layout under
  the same version number.
- A change to version 1: indistinguishable to a Verifier (no eat_profile).

### 2. Shape of the layers: one CoSWID, one evidence file per layer

Recommended: claim 273 keeps exactly one `[258, CoSWID]` entry; the CoSWID's
evidence `file` (key 17) becomes an array with one file entry per layer, each
`{hash (7): [1, h32], fs-name (24): name}`. CoSWID allows a file entry or an
array of them, so the CoSWID stays valid, and measurements (RFC 9711 section
4.2.16) is the claim whose meaning is "the measured software".

Cost of one layer: map head 1, hash key 1, array head 1, algorithm 1, bstr
head 2, digest 32, fs-name key 2, name about 3: about 43 bytes, plus 1 for
the array head once.

Alternatives:

- One `[258, CoSWID]` entry per layer: each CoSWID repeats tag-id, software
  name and entity, about 84 bytes per layer (`TFW_UCCS_COSWID_LEN`), double
  the cost for no added meaning the Verifier uses.
- One submodule per layer under submods (266), beside `"a6"`: a Detached
  Submodule Digest is the digest of a submodule's claims set (RFC 9711
  section 4.2.18), not a measurement of code, so carrying a code hash there
  misstates it; a full submodule claims set per layer costs more than a
  CoSWID entry.

### 3. Layer names

Recommended fs-names, short tstrs so each stays about 3 to 5 bytes:

| Layer | fs-name |
|---|---|
| Boot stage (tfw-boot, ESP32 layer 0, the vendor ROM/secure boot) | `"boot"` |
| Firmware | `"fw"` |
| Application | `"app"` (unchanged) |
| TrustZone secure side | `"s"` |
| Co-processor (M7 on i.MX 95) | `"m7"` |
| OP-TEE TA | `"ta"` |

`"app"` keeps its meaning, the application's evidence; on version 3 it is
present on every image that links an application (32 zero bytes when the
application answers no evidence, decision 6), and `"fw"` is always present. No standard registry names firmware layers in
CoSWID, so the names are this project's, listed in the vector header and the
user docs.

`sdk/go`'s `ApplicationEvidence` keeps answering on version 3 as it does
today: the `"app"` file if present and not all zero, otherwise the `"fw"` file, so a caller
sees the same 32 bytes it sees on versions 1 and 2. `DeviceLayers` (slice 4)
returns every layer by name.

### 4. Root-type claim: a private-use claim with the tier number

Recommended: a private-use claim key in the claims set (RFC 9711 reserves
keys below -65536 for private use; one such key costs 5 bytes) whose value is
the `TFW_CRYPTO_*` tier number as it is in `include/tfw/types.h`: 0 none,
1 software, 2 secure element, 3 TPM 2.0, 4 TrustZone, 5 SoC enclave. The
value set extends and never renumbers, like the status codes. go-xkms maps
the numbers to its appraisal policy.

The claims set is the place because it travels in both the alias certificate
and the signed `ATTEST_CSR` request; the DiceTcbInfo `type` field reaches
only the certificate.

Alternatives:

- The DiceTcbInfo `type` field in the certificate: certificate-only, and
  DiceTcbInfo's `type` names a TCB component, not a root kind.
- A registry go-xkms defines: adds a mapping both projects must keep in step;
  the tier numbers already exist and CAPS reports them.

### 5. Boot-stage measurement source: only where the boot stage hands one over

Recommended: the `"boot"` layer is present only on a platform whose boot
stage hands the firmware a measurement of itself (slice 5, per platform). On
AVR tfw-boot hands none today, and on composed platforms the vendor chain
(MCUboot/TF-M, ESP-IDF, AHAB) owns it, so version 3 on those images carries
no `"boot"` file until that platform's hand-off exists. The firmware never
claims a measurement it did not receive or compute.

### 6. Fixed width: the layer set is a per-image constant

Recommended: the set of layers is fixed at link time by the board and the
feature set (firmware always; application when the image links one; boot,
secure side, co-processor and TA where the board has them), so each image's
version-3 length is one constant pinned by one vector per layer set, and the
certificate template still bakes its DER lengths. A layer whose measurement
is not available at run time (an application that answers no evidence) is
filled with 32 zero bytes rather than dropped, so the length never moves at
run time.

## Effect on the slices

With these answers the slices in [engineering.md](engineering.md#remaining-slices)
read: slice 2 adds `src/caps/uccs_v3.h`/`uccs_v3.c` and `TFWV_UCCS_V3`
vectors (one per layer set the boards use first: `fw`, and `fw`+`app`);
slice 3 fills `"fw"`, `"app"` and the tier in the mint; slice 4 adds
`DeviceLayers`; slice 5 adds `"boot"` per platform.

## Open questions

Each decision above is open until the owner rules; go-xkms's concurrence on
2, 3 and 4 is asked in the same ruling.
