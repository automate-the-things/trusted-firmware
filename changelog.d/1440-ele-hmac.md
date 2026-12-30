### Added

- **The i.MX 95 enclave tier computes HMAC-SHA256** (row `imx95`,
  Refs #1440). On `frdm-imx95-m7` with `CRYPTO=ele`, `tfw_crypto_hmac` asks
  the enclave under a 256-bit key it generates at start-up and never exports.
  The key is volatile, so a MAC does not repeat after a reset. Slot 0 is the
  only slot: another is `TFW_ERR_RANGE` with no message sent, and any enclave
  error is `TFW_ERR_CRYPTO`. It has run against the model enclave only: the
  board's enclave channel is still zero.
### Fixed

- **A late enclave response does not answer the next call.** `tfw_ele_call`
  now empties the messaging unit's receive registers before it sends, so the
  words of a call that timed out are no longer read as the next call's answer.
