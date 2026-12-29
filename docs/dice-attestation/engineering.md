# DICE attestation — engineering

> **Status: NORMATIVE** · Scope: trusted-firmware, SPEC row `dice-attestation` · Last verified: 2026-12-29
> Conflicts with this document are defects. Fix them here first.

See `architecture.md` for design and boundaries; not restated here.

## Row requirements on `main`

The SPEC row `dice-attestation`, requirement by requirement, as `main` stands,
with the file that meets each, the test that proves it and the TCG text it
implements (`../reference/README.md`, "Not redistributable"). HW Req is *TCG
Hardware Requirements for a Device Identifier Composition Engine* rev 78;
Attest Arch is *TCG DICE Attestation Architecture* rev 23; Sym ID is *TCG DICE
Symmetric Identity Based Device Attestation*.

| Requirement | State | Met by | Proved by | TCG |
|---|---|---|---|---|
| Layer 0 CDI from the UDS and the measured image, soft root | met | `boot/tier/cdi_soft.c` | `test/unit/boot/test_boot_cdi_soft_uds.c`; `test/unit/test_dice_evidence.c` (`CDI = HMAC(UDS, SHA-256(code))` against an independent literal) | HW Req §5, form (2) |
| Layer 0 CDI, element root | met | `boot/tier/cdi_atecc.c` | `test/unit/boot/test_boot_cdi_atecc.c` | HW Req §5, form (2) |
| Layer 0 CDI, the RP2350's OTP root: the UDS in OTP page 60, read once and then closed to both security states until the next reset | partial: built and tested over a model of the OTP block; no image links it, and no tool of this repository writes the page. Only a page of 16 valid ECC rows and their 16 complements, with nothing else written, gives a CDI; a blank, torn or otherwise wrong page boots without an identity | `boot/hal/cortex-m/rp2350/boot_otp.c`, `boot/hal/cortex-m/rp2350/rp_otp.c` | `boot/hal/cortex-m/rp2350/test/test_boot_rp2350_otp.c` (the soft root's pinned CDI and device seed from the same UDS; the page closed on every path; the UDS copy cleared last) | HW Req §5, form (2); §6.4 |
| The CDI is cleared once no longer needed | met on the element (the provider's copy, the handoff copy it drains and the driver's response buffer) and in tfw-boot on both tiers (the UDS copy, the HMAC's key (the pads are XORed into it in place), inner digest and context, SHA-256's schedule and working variables, and the hand-over's `cdi` and `block`, the CDI written once, at `TFW_BOOT_HO_CDI`); the application's soft tier is the documented exception (Invariants) | `src/crypto/atecc608a/provider.c`, `src/crypto/atecc608a/atecc.c` (`tfw_atecc_exec` clears its buffer); `boot/tier/cdi_soft.c`, `src/crypto/sha256_small.c`, `boot/boot_main.c` (`tfw_boot_hand_over`) | `test/unit/test_atecc_cdi_clear.c`; `test/unit/boot/test_boot_cdi_soft_clear.c`, `test/unit/boot/test_boot_cdi_atecc_clear.c`, `test/unit/boot/test_boot_hand_over_clear.c`, `test/unit/boot/test_boot_hand_over_erased.c` and its build under the 2560's profile, `test_boot_hand_over_erased_2560` (each against an independent literal; removing any one clear by hand fails one of them). The soft derive and the provisioned hand-over are each checked two ways: the stack, read as the derive returns (the hand-over test through `-Wl,--wrap=tfw_boot_cdi_derive`, since the hand-over's later calls overwrite the derive's frame), and the clear count, the derive's six clears with the UDS copy last, the only check that tells the copy's clear from the HMAC's, which holds the UDS too, and the only one that fails in the sanitizer build, whose frames lie outside the window the stack scan reads. The element's response buffer is file-static, outside any stack scan: its clear is seen by reading the buffer after the derive, and the element test's stack scan finds the model's HMAC, not the firmware's | HW Req §6.4 |
| An unprovisioned device (UDS slot erased, all 0xFF) boots and hands over a valid block with the zero CDI and its tier; no CDI is derived from erased flash | met on the soft tier | `boot/tier/cdi_soft.c` (the erased check), `boot/boot_main.c` (`tfw_boot_hand_over`) | `test/unit/boot/test_boot_hand_over_erased.c`, built twice: `test_boot_hand_over_erased` under the host profile (the 328P's) and `test_boot_hand_over_erased_2560` under the 2560's, the soft row's (the HMAC of an erased slot, an independent literal, is not in the handoff; neither it nor the slot's 32 0xFF bytes is on the stack, read once as the derive returns, through `-Wl,--wrap=tfw_boot_cdi_derive`, and again after the hand-over, so removing the derive's clear of its slot copy fails the stack check; the all-zero DeviceID seed and the version 4 CRC past it; the path's six clears in order, the seed derive's refusal of the slot among them, the only check that sees the `cdi` and `block` clears, since on this path those buffers hold zeros and the public block, nothing from the slot) | HW Req §6.4 |
| First mutable code has exclusive access to the CDI (the MPU clause) | partial: no classic AVR has an MPU, so nothing enforces it in hardware. What is met is the mitigation: tfw-boot clears every copy before the jump (the two rows above) and programs nothing at or above `TFW_BOOT_START`, the boot section BLB1 mode 3 guards. That the lock byte is set to BLB1 mode 3, and that the application's LPM then cannot read the UDS, needs real silicon: no host or simavr test reaches it, and no make target or `tfwprov` step sets the MCU lock byte; `make lock-check` reads it back and refuses a part whose UDS lock bits are not programmed (`mk/arch/avr.mk`, `ARCH_LOCK_CHECK`; procedure: `../security/fuses-and-lockbits.md`) | `boot/boot_main.c`, `boards/*/board_profile.h` (`TFW_APP_WRITE_END`, `TFW_BOOT_REGION_BASE`), `mk/arch/avr.mk` (tfw-boot's `.text` at the boot section's start) | `test/unit/boot/test_boot_geometry.c` (`test_tfw_boot_writes_nothing_in_the_boot_section`), built once per tfw-boot board: `test_boot_geometry` under the host profile (the 328P's), `test_boot_geometry_2560` and `test_boot_geometry_32u4` under theirs (`mk/boot.mk`); the lock bits: none | HW Req §6.4 |
| The seed stays in tfw-boot; the application takes the CDI from the handoff, and a mismatched tier or the zero sentinel leaves it unprovisioned | met | `src/crypto/soft/provider.c`, `src/core/handoff.c` | `test/unit/test_attest.c` and `test/unit/test_crypto_soft.c` (the handoff refusals), `test/unit/test_dice_evidence.c` | HW Req §5 |
| UCCS evidence carrying the nonce, in the alias certificate | met (element) | `src/caps/alias.c`, `src/caps/uccs.c` | `test/unit/test_alias.c`, `test/unit/test_uccs.c`, `testdata/uccs_vectors.h`, `sdk/go/cmd/tfwctl/e2e_dice_test.go` | Attest Arch §6.1.4 (`tcg-dice-UCCS-evidence`, 2.23.133.5.4.6) |
| The CoSWID claim 273 fields | met | `src/caps/uccs.c` | `test/unit/test_uccs.c`, `testdata/uccs_vectors.h` | Attest Arch §6.1.4 (the evidence it carries); the tag is RFC 9393's |
| The `ATTEST` frame: nonce inside the signed span, layout as `api.md` | met | `src/caps/attest.c` | `test/unit/test_attest.c`; `test/unit/test_dice_evidence.c` pins all 164 bytes of a soft-root frame | Sym ID |
| The device-templated PKCS#10 for ACME finalize, with no signing oracle | met on every image that carries `ATTEST_CSR` (Configuration, below) | `src/caps/csr.c` | `test/unit/test_csr.c`, `TFWV_CSR_CRI` in `testdata/vectors.h` | — (RFC 2986) |
| `CRYPTO=auto` on the 2560: the element when one answers, else the soft root | met | `src/crypto/auto/provider.c`, `boards/atmega2560/profile.mk` | `test/unit/test_crypto_auto.c`, `sdk/go/cmd/tfwctl/e2e_auto_test.go`, `xkms/e2e/soft_enroll_test.go` | — |
| Behind a stock bootloader `ATTEST` says not provisioned | met | `src/crypto/soft/uds_flash.c` | `test/unit/test_uds_flash.c`, `test/unit/test_attest.c` | — |
| The evidence names the root that signed it, in `AlgID`: `0x10` (HMAC-SHA256) and `0x11` (ES256) the soft root, `0x01` (ES256) the element | met on every board that attests: the soft HMAC identity is `0x10` from the provider; the 2560's soft root signs ES256 (`SOFT_ID=p256`) as the element does, so `ATTEST` writes `0x11` when the signing provider's tier is `TFW_CRYPTO_SOFTWARE`. The provider contract keeps `0x01`, so the alias certificate and CSR still sign `ecdsa-with-SHA256`. `AlgID` is outside the signed span (`api.md`) | `src/caps/attest.c` (`build`), `src/crypto/soft/provider.c`, `src/crypto/soft/id_hmac.c`, `src/crypto/atecc608a/provider.c` | `test/unit/test_attest_root.c` (every tier and algorithm pair against wire literals; the signed digest the same under either root, an independent literal), `test/unit/test_attest.c`, `test/unit/test_dice_evidence.c`, `sdk/go/softroot_tfwsim_test.go`, `sdk/go/cmd/tfwctl/e2e_dice_test.go` (the auto image with no element: `0x11`), `sdk/go/cmd/tfwctl/e2e_auto_test.go` (with the element: `0x01`) | Sym ID |
| The 328P only with an element: its default and only row is `CRYPTO=atecc608a`, `CRYPTO=soft` is refused at build time | met | `boards/atmega328p/profile.mk` (`CRYPTO ?= atecc608a`, `BOARD_TIERS`, `BOARD_REFUSED_TIERS`), `mk/firmware.mk` (the `$(error ...)`) | `scripts/test_board_rows.py` | — |
| With no element answering, the 328P image stays functional and `ATTEST` says not provisioned | met | `src/crypto/atecc608a/provider.c` (`tfw_crypto_sign`: `TFW_ERR_NOT_PROVISIONED` when absent at init) | `test/unit/test_atecc.c`, `sdk/go/cmd/tfwctl/e2e_dice_test.go` (`--no-element`), `test/integration/simavr/harness.c` | — |
| P-256 DeviceID on every board, soft root included, no RSA (#48) | met on the 2560's soft root (`SOFT_ID=p256`, the `mk/firmware.mk` default: it signs ES256 with the DeviceID whose seed tfw-boot derives and hands over in handoff v4, #173) and on the ESP32-P4 (`src/hal/esp32/crypto_hmac_p256.c`); met on the ATmega328P, which builds only the element tier; unmet on the ATmega32U4's soft image (`SOFT_ID=hmac`) and on the ATtiny85, which has no DeviceID | `src/crypto/soft/id_p256.c`, `src/crypto/deviceid_p256.c`; `boot/tier/cdi_soft.c` (`tfw_boot_cdi_device_seed`), `boot/boot_main.c` | `test/unit/test_soft_id_p256.c` (the pinned point and ES256 signature, independent of the CDI, the seed and scalar zeroed), `test/unit/test_deviceid_p256.c`; `test/unit/boot/test_boot_hand_over_clear.c` (the seed cleared), `test/unit/boot/test_boot_hand_over_erased.c` (the zero seed of an erased slot); `xkms/e2e/soft_enroll_test.go` (the soft DeviceID enrolled through device-attest-01) | — (ES256: RFC 6979, SEC 2) |
| The chain carries the root type (go-xkms) | met (#48): the alias certificate's `DiceTcbInfo` carries `vendorInfo` [8] after `flags` [7], holding the bytes go-xkms's `RootTypeVendorInfo` returns: the software root-type OID under the soft root (which also sets `notSecure`, #213), the hardware OID only on the named hardware tiers (secure element, TPM 2.0, TrustZone, SoC enclave; `TFW_CRYPTO_NONE` and an unknown tier take the software value). go-xkms reads the root type only from a chain verified to a trusted DICE root (the endorsed DeviceID path), so `xkms/e2e/root_type_test.go` (`TestAliasCertificateRootTypeThroughDiceVerify`) verifies a firmware-emitted alias certificate through `dice.Verify` with the DeviceID as the trusted root and requires `RootTypeHardware` on the element tier and `RootTypeSoftware` under the soft root; the same chain unanchored reports `RootTypeUnreported`, as the raw-key soft-root e2e records. The tier is also stated in `CAPS` (software tier, ES256 alone) and in the `ATTEST` frame's AlgID (`0x11`) | `src/caps/alias_tmpl_v1.c`, `src/caps/alias_tmpl_v2.c` | `test/unit/test_alias.c`, `test/unit/test_alias_v2.c`, `xkms/e2e/soft_enroll_test.go` (`TestSoftRootEnrollsThroughDeviceAttest01`, serial and Ethernet) | Attest Arch §6.1, an evidence extension; the encoding is go-xkms's |
| `DiceTcbInfo` / `vendorInfo` fields | met: the alias certificate carries `DiceTcbInfo`, non-critical, its `flags` stating the root (#213) and its `vendorInfo` naming the root type (#48, go-xkms's `RootTypeVendorInfo` encoding) | `src/caps/alias.c` | `test/unit/test_alias.c`, `testdata/uccs_vectors.h`; `xkms/e2e/root_type_test.go` (go-xkms reads the vendorInfo as `RootTypeHardware` and `RootTypeSoftware` on a chain anchored at the DeviceID) | Attest Arch §6.1, `tcg-dice-TcbInfo` |

## Exported surface

### `include/tfw/crypto.h` — the provider contract, substituted at link time

| Symbol | Signature | Note |
|---|---|---|
| `tfw_crypto_init` | `tfw_status_t(void)` | takes the CDI tfw-boot handed off (soft tier; derives locally only with no valid handoff) or learns whether the element holds a UDS; never errors on an unprovisioned device |
| `tfw_crypto_tier` | `tfw_crypto_tier_t(void)` | `TFW_CRYPTO_NONE`\|`SOFTWARE`\|`SECURE_ELEMENT`\|`TPM2`\|`TRUSTZONE`\|`SOC_ENCLAVE` = 0/1/2/3/4/5 |
| `tfw_crypto_algorithms` | `uint16_t(void)` | bitmap: `TFW_ALGBIT_ECDSA_P256_SHA256`\|`ED25519`\|`HMAC_SHA256` |
| `tfw_crypto_random` | `tfw_status_t(uint8_t *out, uint8_t len)` | `TFW_ERR_CRYPTO` on a tier with no entropy source |
| `tfw_crypto_sha256` | `tfw_status_t(const uint8_t *data, uint16_t len, uint8_t out[32])` | |
| `tfw_crypto_hmac` | `tfw_status_t(uint8_t slot, const uint8_t *data, uint16_t len, uint8_t out[32])` | the DICE one-way function; `slot` never crosses the bus |
| `tfw_crypto_sign` | `tfw_status_t(const uint8_t digest[32], uint8_t sig[64], uint8_t *alg_id)` | writes the algorithm actually used |
| `tfw_crypto_pubkey` | `tfw_status_t(uint8_t out[64])` | `TFW_ERR_NOT_PROVISIONED` or `TFW_ERR_UNSUPPORTED` (symmetric tier) |
| `tfw_crypto_counter` | `tfw_status_t(uint8_t idx, uint32_t *out)` | monotonic; backs `BootCount` and rollback |
| `tfw_crypto_verify_operator` | `tfw_status_t(const uint8_t digest[32], const uint8_t sig[64], const uint8_t pubkey[64])` | implemented by the ATECC608 element (`src/crypto/atecc608a/provider.c`, and `auto` when the element answers), the STM32H5 PKA (`src/crypto/stm32h5/provider.c`), the i.MX 95 enclave (`src/crypto/ele/provider.c`), the OPTIGA (`src/crypto/optiga/optiga_crypto.c`) and the ESP32 provider (`src/hal/esp32/crypto_hmac_p256.c`); `TFW_ERR_UNSUPPORTED` on the soft tier (`src/crypto/soft/provider.c`, though an HSM board's soft image links `src/crypto/soft/verify_p256.c` instead) and the MCX N94x ELS tier; `TFW_ERR_CRYPTO` on a bad signature |
| `tfw_crypto_verify_image` | `tfw_status_t(const uint8_t digest[32], const uint8_t sig[64])` | implemented by the ATECC608 element (and `auto` when the element answers), under its stored key, and by the i.MX 95 enclave (`src/crypto/ele/provider.c`), under the image's own key slot once its hash is the platform block's `pubkey_hash`; `TFW_ERR_UNSUPPORTED` on every other tier, tfw-boot verifying the image there; `TFW_ERR_CRYPTO` on a bad signature |

### `src/caps/attest.h` / `src/caps/alias.h` / `src/caps/csr.h` / `src/caps/tmpl.h` / `src/caps/uccs.h`

| Symbol | Note |
|---|---|
| `tfw_attest_cmd(tfw_reader_t *, tfw_writer_t *)` | dispatch handler for `ATTEST` |
| `tfw_attest_device_id()` / `tfw_attest_fw_hash()` | `TFW_ATTEST_ID_LEN`/`TFW_SHA256_LEN` bytes: the platform block's serial (`src/core/platform_id.c`) and the hash tfw-boot handed off (`src/core/handoff.c`) |
| `tfw_attest_measurement(uint8_t out[32])` | claim 273's value: the application's evidence, else the firmware hash |
| `tfw_attest_reset_state(void)` | test seam |
| `tfw_alias_parts_t` | `{nonce, ueid, fw_hash, layer_fw, layer_app, hwmodel, pubkey, sig, tier}`; `fw_hash` is claim 273's value (`tfw_attest_measurement`), `layer_fw`, `layer_app` and `hwmodel` are read by the version 3 template only, `tier` picks the software root's template — lets the DER vectors be pinned with no crypto provider linked at all |
| `tfw_alias_tbs_digest(const tfw_alias_parts_t *, uint8_t out[32])` | SHA-256 over the TBSCertificate |
| `tfw_alias_cert(const tfw_alias_parts_t *, uint16_t off, uint8_t *out, uint8_t cap, uint16_t *total, uint8_t *got)` | emits one window of the certificate |
| `tfw_alias_cmd` / `tfw_alias_reset_state` | dispatch handler for `ATTEST_CERT`; test seam |
| `tfw_alias_measurement_for(const uint8_t *b, uint8_t out[32])` | the claim 273 bytes of the certificate last minted for nonce `b`, else `TFW_ERR_BAD_ARGC` |
| `tfw_alias_layers_for(const uint8_t *b, tfw_alias_parts_t *p)` | the layer values of the certificate last minted for nonce `b`, for the request's claims set |
| `tfw_alias_hwmodel(tfw_crypto_tier_t tier, uint8_t out[TFW_ALIAS_HWMODEL_LEN])` | the version 3 claims set's `hwmodel` value for a tier |
| `tfw_alias_sources(const tfw_alias_parts_t *, const uint8_t *own, uint8_t uccs[TFW_ALIAS_CLAIMS_LEN], const uint8_t *src[])` | encodes the claims set and fills the source slots (`TFW_ALIAS_SRC_*`) both templates' steps read from |
| `tfw_csr_cri_digest(const tfw_alias_parts_t *, uint8_t out[32])` | SHA-256 over the CertificationRequestInfo; `p->nonce` is `b`, `p->sig` unread |
| `tfw_csr_cri(const tfw_alias_parts_t *, uint16_t off, uint8_t *out, uint8_t cap, uint16_t *total, uint8_t *got)` | emits one window of the CRI, with `tfw_alias_cert`'s contract; the command never sends it, so this is the seam the vectors pin |
| `tfw_csr_cmd(tfw_reader_t *, tfw_writer_t *)` | dispatch handler for `ATTEST_CSR` |
| `tfw_tmpl_step_t` / `tfw_tmpl_emit` / `tfw_tmpl_digest` | the one template walker: a PROGMEM table of `{src, off, n}` steps whose kind is a verbatim PROGMEM run, a RAM run, a RAM run as lowercase hex, or a positive-INTEGER byte; `emit` copies a window out, `digest` hashes the whole |
| `tfw_uccs_encode(tfw_writer_t *, const uint8_t *nonce, uint8_t nonce_len, const uint8_t *ueid, const uint8_t *fw_hash)` | the claims set only; not a general CBOR encoder and must not become one |

### `include/tfw/protocol.h` — wire constants

`TFW_CMD_ATTEST` 0x60, `TFW_CMD_ATTEST_CERT` 0x63, `TFW_CMD_ATTEST_CSR` 0x64 · `TFW_ATTEST_VERSION` 1,
`TFW_ATTEST_NONCE_LEN` 16, `TFW_ATTEST_ID_LEN` 16, `TFW_ATTEST_LEN` 164,
`TFW_ATTEST_PAGE` 48 · `TFW_ALIAS_NONCE_LEN` 32, `TFW_ALIAS_PAGE` 60 ·
`TFW_ALG_NONE` 0x00, `TFW_ALG_ECDSA_P256_SHA256` 0x01, `TFW_ALG_ED25519` 0x02,
`TFW_ALG_HMAC_SHA256` 0x10, `TFW_ALG_ECDSA_P256_SHA256_SOFT` 0x11 (`ATTEST` only) ·
`TFW_UCCS_LEN` 151, `TFW_UCCS_COSWID_LEN` 84
· `TFW_UCCS_OFF_UEID` 40, `TFW_UCCS_UEID_LEN` 17 (`src/caps/uccs.h`) ·
`TFW_CSR_CRI_LEN` 365 under the version 1 template, 470 under version 2 (`src/caps/csr.h`, `TFW_ALIAS_CSR_CRI_LEN`).

### `sdk/go` (package `tfw`)

`Device.Attest(ctx, nonce []byte) ([]byte, error)`,
`Device.AttestCert(ctx, nonce []byte) ([]byte, error)` — `sdk/go/attest.go`.
`CmdAttest`, `CmdAttestCert`, `AttestNonceLen`=16, `AliasNonceLen`=32,
`EvidenceLen`=164. `CryptoTier` (`CryptoNone`/`CryptoSoftware`/
`CryptoSecureElement`/`CryptoTPM2`/`CryptoTrustZone`/`CryptoSoCEnclave`), `Caps.CryptoTier`, `Caps.Algorithms`,
`FeatureAttest` — `sdk/go/device.go`.

`Device.AttestCSR(ctx, b [AliasNonceLen]byte) ([CSRSigLen]byte, error)`,
`CmdAttestCSR` 0x64, `CSRSigLen` (64), `FeatureAttestCSR` (CAPS bit 15) —
`sdk/go/attestcsr.go`. Transport only: it checks CAPS bit 15, sends
`ATTEST_CSR`, and returns the device's `r‖s`. The CertificationRequestInfo, the
DER wrapping and the check of the signature are certificate-profile work and
go-xkms's (go-xkms#1441), so `sdk/go` holds no copy of the template and no Go
mirror of the CSR vectors; `TFWV_CSR_CRI` and `TFWV_CSR_CRI_DIGEST` stay in
`testdata/vectors.h`, pinned by `test_csr.c`.

## Invariants

- **The nonce is always inside the signed span.** `attest.c` hashes
  `evidence[0:OFF_ALG)` (73 bytes; `AlgID` is not in it) before signing,
  which includes `OFF_NONCE`; `alias.c` signs a digest of the whole TBS, which includes the
  UCCS claims set. An evidence frame or certificate whose nonce falls outside
  what was hashed is not evidence of anything.
- **A page fetch with nothing minted is refused**, not zero-filled:
  `tfw_attest_cmd`/`tfw_alias_cmd` return `TFW_ERR_BAD_ARGC` when `have_evidence`
  / `have_cert` is false. A stale read must not look like a valid answer.
- **Page offsets are computed at 16-bit width before narrowing.** `page *
  TFW_ATTEST_PAGE` overflows a `uint8_t` at page 6; the bound is checked wide
  or it is not a bound (`src/caps/attest.c`). `TFW_ALIAS_PAGE` (60) times a
  byte page stays inside `uint16_t`, so `tfw_alias_cert`'s own bound suffices.
- **A page at or past the end is `TFW_ERR_RANGE`, never an empty success.** An
  empty success is indistinguishable from "the document ended here" to a
  host that has lost count.
- **The TBS template is size-asserted, not trusted.** `_Static_assert(TBS_PREFIX_LEN == 264u)`,
  `_Static_assert(TBS_LEN == 415u)` and, for the software root's certificate,
  `_Static_assert(SOFT_TBS_LEN == 416u)` in `src/caps/alias_tmpl_v1.c` (v2:
  268, 520 and 521 in `src/caps/alias_tmpl_v2.c`); the pinned v1 certificate
  is 504 bytes. `TFW_UCCS_LEN` (151) is asserted equal to the envelope
  (67) plus the CoSWID (84) in `src/caps/uccs.c`. A claims set of any other
  length would produce DER length fields that disagree with the bytes that
  follow them.
- **`tfw_uccs_encode` refuses a nonce of any width but `TFW_ALIAS_NONCE_LEN`**
  (`TFW_ERR_RANGE`) and refuses a claims set that did not fit exactly
  (`TFW_ERR_TOO_LONG`); nothing partial is ever reported as success.
- **A certificate is refused rather than mis-labelled.** `alias.c`'s `mint()`
  requires the provider to report `TFW_ALG_ECDSA_P256_SHA256`; any other
  algorithm returns `TFW_ERR_UNSUPPORTED` rather than a certificate whose
  `signatureAlgorithm` field lies about what signed it. `tfw_csr_cmd` refuses
  the same way, for the CSR the host will wrap around its signature.
- **The DeviceID key signs only fixed templates whose host fields are
  fixed-width.** Three structures, no more: the `ATTEST` frame, the alias
  `TBSCertificate`, and the `ATTEST_CSR` CertificationRequestInfo. The host
  contributes a nonce to each — 16 or 32 bytes, checked by the dispatcher — and
  nothing else; no host value can change a length, a tag or which document it
  is. A fourth signed structure, or a host-supplied digest, subject or
  extension, is a change to `docs/security/threat-model.md` first.
- **Each signed structure is unparseable as the others.** The frame opens
  `0x01`, not a SEQUENCE; the TBS has `A0 03` (its `[0]` version) at offset 4
  where the CRI has `02 01 00`; the CRI's `30 00` at offset 7 is where a TBS
  needs an AlgorithmIdentifier with a mandatory OID. `test/unit/test_csr.c`
  checks all six directions against real output.
- **One walker, one copy of each shared header.** The CRI reads its
  SubjectPublicKeyInfo header and its evidence-Extension header out of the
  alias template prefix `tfw_alias_tmpl_prefix` (`TFW_ALIAS_TBS_OFF_SPKI_HDR`, `TFW_ALIAS_TBS_OFF_UCCS_EXT`),
  and both documents are emitted by `tfw_tmpl_emit`. The CRI's permanentIdentifier
  is the lowercase hex of the full UEID (type byte + DeviceID, 34 digits,
  go-xkms#1441), read from the `ueid` claim inside the encoded claims set at
  `TFW_UCCS_OFF_UEID`, so there is one source for the UEID, not two. Every DER
  length above that hole is derived at compile time from the hole widths;
  `csr.c` asserts that its steps add up to 365 and that its outer length is
  365 − 4.
- **The two nonces never merge.** `TFW_ATTEST_NONCE_LEN` (16, runtime
  freshness) and `TFW_ALIAS_NONCE_LEN` (32, enrolment) are checked by the
  dispatcher's declared arity in `src/core/commands.def`; a command sees only
  its own width.
- **CDI zeroization is tier-specific, and both tiers are honest about it.** The element tier (`src/crypto/atecc608a/provider.c`) never
  signs with the CDI — the DeviceID key is element-resident, not
  CDI-derived — so `tfw_crypto_init` holds it in a stack buffer that exists
  only long enough to learn whether the element has a UDS, and clears it
  before returning; the driver (`src/crypto/atecc608a/atecc.c`) clears the
  static buffer the element's answer was read into at the end of every
  `tfw_atecc_exec`. The normative rule (DICE HW Requirements §6.4, "cleared
  once no longer needed") is genuinely met there, and
  `test/unit/test_atecc_cdi_clear.c` sees each clear. The software tier
  (`src/crypto/soft/provider.c`) cannot meet it: its CDI keys
  `tfw_crypto_hmac`, is the signing key of the HMAC identity (`id_hmac.c`,
  the ATmega328P and ATmega32U4) and gates every signature of the P-256 one
  (`id_p256.c`, whose seed and scalar are derived from the UDS per call and
  zeroed), so it stays resident for the process lifetime by necessity, and
  the code says so rather than claiming otherwise.

## Error semantics

| Status | Where it comes from here | Meaning |
|---|---|---|
| `TFW_ERR_BAD_ARGC` | dispatcher arity check; page fetch with no prior mint; `ATTEST_CSR` with any `b` but 32 bytes | payload length wrong, or a page asked for before a nonce |
| `TFW_ERR_RANGE` | page past the end; `tfw_uccs_encode`'s nonce-width check | value outside the permitted interval |
| `TFW_ERR_NOT_PROVISIONED` | `tfw_crypto_sign`/`pubkey` on a present-but-unseeded element, or the soft tier with no CDI (a refused or empty handoff) | identity has not been provisioned yet |
| `TFW_ERR_CRYPTO` | `tfw_crypto_random` on `TFW_CRYPTO_NONE`, or an element that will not wake | the crypto provider failed the operation |
| `TFW_ERR_UNSUPPORTED` | every other provider op on `TFW_CRYPTO_NONE` (sha256, hmac, sign, pubkey, counter, both verifies); `ATTEST_CERT`/`ATTEST_CSR` compiled in under a provider with no asymmetric key (a host test build; no board's image pairs them); an algorithm mismatch in `mint()` or `tfw_csr_cmd` | this root of trust cannot do it |
| `TFW_ERR_UNKNOWN_CMD` | `ATTEST`/`ATTEST_CERT`/`ATTEST_CSR` on a build with the feature off | no table entry for this command id |
| `TFW_ERR_INTERNAL` | `tfw_alias_sources` if the claims set did not encode to `TFW_UCCS_LEN` | a condition the firmware believes impossible |
| `TFW_ERR_TOO_LONG` | `tfw_uccs_encode` overflow | request/response exceeded a bound |

`TFW_ERR_UNSUPPORTED` vs `TFW_ERR_UNKNOWN_CMD` is deliberate: the first says
this firmware knows what the command is and this root of trust cannot answer
it; the second says the command does not exist in this build at all.

## Configuration

| Symbol | Default | Effect |
|---|---|---|
| `TFW_FEATURE_ATTEST` | 0 | gates `ATTEST` into `src/core/commands.def`; "lands with the crypto provider" |
| `TFW_FEATURE_ALIAS_CERT` | 0 | gates `ATTEST_CERT`; on only where the linked provider has an asymmetric key |
| `TFW_FEATURE_ATTEST_CSR` | 0 | gates `ATTEST_CSR` and `src/caps/csr.c`; selected only beside `ALIAS_CERT`, and a board profile can turn it off alone. CAPS bit 15 |
| `TFW_FEATURE_PROVISION` | 0 | gates `PROV_GENKEY`/`PROV_SEED_UDS`/`PROV_LOCK`/etc.; a jig-only image |
| `CRYPTO=` | the board profile's tier; `soft` only when the profile names none (the 328P's is `atecc608a`) | link-time provider selection: `none`, `soft`, `atecc608a`, `auto` or `optiga`, plus the arch's `ARCH_CRYPTO_TIERS` (`mk/firmware.mk`) |

`TFW_FEATURE_ALIAS_CERT` is off on `boards/attiny85`,
`boards/atmega32u4` and `boards/frdm-imx95-m7` (`board_profile.h` in each) — the ATtiny85 has no
asymmetric tier at all, and the ATmega32U4's DFU-bootloader flash budget does
not fit the certificate builder alongside everything else. `ATTEST` still
works on the ATmega32U4; the ATtiny85 does not attest (`TFW_FEATURE_ATTEST`
0).

`TFW_FEATURE_ATTEST_CSR` follows `ALIAS_CERT` and so is absent on all three.
The ATmega32U4's profile also turns it off by name, so it stays off even if
the certificate builder ever fits; a part without it is excluded from ACME
enrolment.

So **of the AVR boards, the ATmega2560's `atecc608a` and `auto` images and the
ATmega328P's `atecc608a` image carry `ATTEST_CSR`**, and only they can prove
possession of the DeviceID key at ACME finalize. The 328P's profile ties the
command to `TFW_FEATURE_ALIAS_CERT`, so the soft tfwsim, which takes the
certificate out, leaves it out too. On the other AVR boards 0x64 answers
`TFW_ERR_UNKNOWN_CMD` and CAPS bit 15 is clear. `make board-sweep` compiles
each board's descriptor test with its element tier's own feature flags
(`make feature-defs`) and pins this per board; `test_dispatch` pins, on the
328P host build, that the command is known, that CAPS bit 15 is set, and that
the host's unprovisioned soft DeviceID refuses it with
`TFW_ERR_NOT_PROVISIONED`. No Nano has yet
run it on hardware.

## Test strategy

| What | Where |
|---|---|
| Frame/claims/certificate unit tests | `test/unit/test_attest.c`, `test/unit/test_alias.c`, `test/unit/test_csr.c`, `test/unit/test_uccs.c` — run with `make test` |
| CSR vectors | `TFWV_CSR_CRI` (365 bytes) and `TFWV_CSR_CRI_DIGEST` in `testdata/vectors.h`, from an independent encoder and checked with `openssl req`; `test_csr.c` also checks that the alias certificate is byte-identical, that `b` moves exactly 32 bytes, and that the signature verifies under the model key |
| Wire vectors, pinned literals | `testdata/vectors.h`, `testdata/uccs_vectors.h`; a vector mismatch is a wire break, not a test to update. The alias certificate vectors (`TFWV_ALIAS_CERT`, 504 bytes; `TFWV_ALIAS_V2_CERT`, 609 bytes; their TBS digests) are derived by `xkms/avr/internal/vecgen`, which builds the certificate with go-xkms's `RootTypeVendorInfo` in `DiceTcbInfo` |
| The soft root's DICE chain, end to end | `test/unit/test_dice_evidence.c`: a fixed UDS and image give the CDI (HW Req §5, form (2)), and the handed-off CDI gives all 164 bytes of the `ATTEST` frame. Every literal was computed by an independent implementation (Python `hmac`/`hashlib`) from the TCG text and `api.md`, not by this code |
| Malformed-certificate vectors | `TFWV_ALIAS_CERT_BAD_OUTER` (every X.509 parser rejects it), `TFWV_ALIAS_CERT_BAD_INNER` (OpenSSL and `cryptography` both accept it — the extension-blind failure this project has to fear; `test_alias.c` walks the extension's own DER to catch it) |
| Go SDK paging and nonce-width tests | `sdk/go/attest_test.go` — `make sdk-test` |
| Cross-implementation / simulator | `sdk/go/cmd/tfwctl/e2e_firmware_test.go`, against `tfwsim` (`make tfwsim`, then `make ci`) |
| Element-tier simulator: evidence over the wire | `sdk/go/cmd/tfwctl/e2e_dice_test.go`, against `tfwsim-atecc608a` (`make tfwsim-atecc608a`; `make sdk-test` builds it). The alias certificate parses with `crypto/x509`, carries ueid and FWHash and binds the nonce; its signature verifies under the DeviceID test key with `x509.CheckSignature` and `ecdsa.VerifyASN1`, and so does the `ATTEST` frame's, and each rejects a flipped bit or another key. The C side pins the model's curve against RFC 6979 A.2.5 and an independent derivation (`test/unit/test_model_p256.c`). |
| Element-backed build | `make firmware-attested` (`CRYPTO=atecc608a`); the default `make firmware` links it too: the ATmega2560's default `CRYPTO=auto` carries the element beside the soft root, and the ATmega328P's default is `CRYPTO=atecc608a` (their `profile.mk`) |
| C/Go vector agreement | `make verify-vectors` |

## Observability

There is no logging subsystem on the device; the only signal a host has is
`CAPS`. The crypto tier (byte 9) and the algorithm bitmap (bytes 14–15, both
little-endian within the `CAPS` payload) are reported **before** a host
decides what any evidence is worth — `src/caps/sys.c`. `tfwctl caps` surfaces
both as `root of trust` and `algorithms`; see `cli.md`.
