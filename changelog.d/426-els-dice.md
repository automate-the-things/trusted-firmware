### Added

- **An MCXN947 EdgeLock DICE provider, tested against the ELS model** (#426).
  `src/crypto/mcxn94x/dice_crypto_els.c` gives the DICE core its keys from the
  ELS driver: an HKDF derivation from the device key, with SHA-256 of the
  secret and label as the derivation data, then P-256 key generation inside
  ELS. The private keys never leave ELS; the public key is the copy key
  generation returned, since ELS has no separate export. Any failed command
  deletes both key slots. `test_dice_core_els` runs the DICE core's existing
  vectors over this provider, and `test_dice_crypto_els` covers each refusal.
  The device key slot number is not confirmed, and the provider has not run
  on a board yet.
