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
  digest. No wire change.
