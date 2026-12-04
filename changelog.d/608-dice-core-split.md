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
