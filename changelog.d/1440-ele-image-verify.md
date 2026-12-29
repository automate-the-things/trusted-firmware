### Added

- **The i.MX 95 enclave tier verifies an image's signature** (row `imx95`,
  Refs #1440). On `frdm-imx95-m7` with `CRYPTO=ele`, `tfw_crypto_verify_image`
  asks the enclave under the key in the image's own slot
  (`boot/verify/p256_key_slot.c`), once the slot's SHA-256 is the
  `pubkey_hash` of the platform block. An erased slot, a block that does not
  parse or a key that is not the pin is refused with no message sent, and any
  enclave error is `TFW_ERR_CRYPTO`. It has run against the model enclave
  only: the board's enclave channel is still zero, so the tier refuses every
  image until it is set.
