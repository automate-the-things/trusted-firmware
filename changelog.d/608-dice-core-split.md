### Changed

- **The DICE service splits into a core and a crypto provider seam** (#608,
  slice 1). `src/tz/dice_core.c` holds the DICE state and every operation on
  secure buffers, with no CMSE in it, so a TF-M partition can run it;
  `src/tz/dice_service.c` keeps only the `TFW_NSC` entries and their non-secure
  pointer checks. Every hash, MAC and P-256 step the core takes goes through
  `src/tz/dice_crypto.h`, which holds the two keys by slot; the soft provider
  (`dice_crypto_soft.c`) is today's code behind it. The alias certificate's
  TBS is now hashed through the provider. A provider refusal answers
  `TFW_ERR_CRYPTO` and clears the core. `test_dice_service` passes unchanged;
  the new `test_dice_core` runs its vectors through the core and, with a
  counting provider, shows each operation's steps, each refusal, and that every
  answer comes from the provider.
- **The DICE core builds and signs the ATTEST frame and the CSR itself** (#608,
  slice 2). `tfw_dice_core_attest` lays out the 164-byte `ATTEST` evidence
  frame from the host's challenge and secure state and signs it with the
  DeviceID key; `tfw_dice_core_csr` emits the PKCS#10
  CertificationRequestInfo for the host's nonce, with the DeviceID public key
  as subject, and answers its DeviceID signature as `ATTEST_CSR` does. Both
  are byte-equal to the soft tier's answers for the same inputs and verify
  under the DeviceID public key. A new test lists every core operation and
  shows the DeviceID key signs only the provider's hash of bytes the core laid
  out, never a digest the caller chose; the alias key alone signs the caller's
  digest. The test's provider records what each hash was taken over, so every
  DeviceID signature, the alias certificate's included, is checked to be over
  the hash of the TBS, frame or CRI the soft tier builds for the same inputs.
  No wire change.
- **The DICE core gets a PSA Crypto provider** (#608, slice 3).
  `src/tz/tfm/dice_crypto_psa.c` makes the DeviceID and alias keys as volatile
  P-256 key pairs, each the soft provider's key for the same secret and
  label: the secret is imported as a one-use HMAC key, `psa_mac_compute`
  gives the seed HMAC-SHA256(secret, label), the seed is mapped to a scalar
  as `deviceid_p256.c` maps it and `psa_import_key` makes the key, the seed
  zeroed on every path (PSA draws no key from a secret given as bytes, plan
  Q10 (b)). A key whose destroy fails keeps its handle for clear and the
  next derive to retry; derive never drops it for a new one. Keys have usage
  `PSA_KEY_USAGE_SIGN_HASH` alone and one algorithm, deterministic ECDSA over
  SHA-256, so neither key is ever exportable; it signs with `psa_sign_hash`,
  hashes with `psa_hash_compute`, destroys both keys on clear, and answers
  every PSA error as `TFW_ERR_CRYPTO`. It uses PSA Crypto only, no storage
  service. A host fake of those PSA calls (`test/mock/psa/crypto.h`,
  `test/mock/psa_fake.c`) records each key's attributes and refuses an export
  usage or a second algorithm; `test_dice_crypto_psa` checks the key policy,
  the error mapping and clear, and `test_dice_core_psa` runs the slice 1 and 2
  core vectors over the PSA provider. Host code only; no wire change.
- **The DICE partition's message dispatch** (#608, slice 4a).
  `include/tfw/dice_psa.h`, shared by the secure partition and the
  non-secure client, numbers one PSA service: its id, six message types (one
  per DICE core operation the non-secure side may call: the DeviceID and
  alias public keys, the alias signature, an alias certificate page, the
  `ATTEST` frame and the `ATTEST_CSR` signature) and each type's fixed vector
  sizes. `src/tz/tfm/dice_partition.c` checks each message whole before it
  reads anything, copies the in-vectors into secure buffers with `psa_read`,
  calls the core and replies with the core's status, writing the out-vectors
  only on success. An unlisted type, a wrong vector count or size and a short
  out-vector are refused with nothing written, so no other message reaches
  the core. The `ATTEST` boot count and uptime are the partition's own, never
  the caller's. A host fake of the partition-side PSA calls
  (`test/mock/psa/service.h`) records what is written; `test_dice_partition`
  shows each type answers what the core answers for the same input, and each
  refusal. Host code only; the TF-M build is slice 4b. No wire change.
- **`make tfm-secure BOARD=stm32h573i-dk`: a TF-M build with the DICE
  partition, never run** (#608, slice 4b). Never run; generated names and the
  dead-code link assumption unverified: nobody has run this build yet, so the
  names of the files TF-M generates from the manifest and the assumption that
  the linker drops the core's unused code are unchecked until the first real
  build. `scripts/tfm-build.sh` is written to fetch TF-M v2.3.1 at
  the pinned tag and commit into a work directory outside the tree (default
  `/tmp/tfm-build/<board>`; one inside the tree is refused) and builds BL2
  and the Profile Medium secure image with the partition in `src/tz/tfm`
  and without TF-M's Initial Attestation service, then checks the secure
  image's symbols: the partition is linked, and no micro-ecc,
  `src/crypto/sha256.c` or Initial Attestation code is. The pins and the
  fetch moved to `scripts/tfm-pins.sh`, which `scripts/tfm-measure.sh` now
  shares. The partition's manifest makes it one Application RoT IPC
  partition with one stateless service at `dice_psa.h`'s id, depending on
  the Crypto service only. Until a UDS is provisioned the partition's core
  stays uninitialised and answers `TFW_ERR_NOT_PROVISIONED`; only
  `make tfm-secure-dev` (`tfm-build.sh --dev-inputs`) builds a development
  image whose core runs on fixed test inputs, and the symbol check refuses
  that image's marker in any other build and requires it in that one. A
  failed init answers `TFW_ERR_CRYPTO`. `scripts/test_tfm_build.py` runs the
  script with stub tools. The template walker (`src/caps/tmpl.c`) no longer
  names SHA-256: its signing pass moved to `src/caps/tmpl_digest.c`, which
  the partition leaves out, so the secure image links no `tfw_sha256_*`.
  The build needs the network and an Arm toolchain and is not
  in CI yet. No wire change.
