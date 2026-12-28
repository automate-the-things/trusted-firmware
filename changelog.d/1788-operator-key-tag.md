### Added

- **The ESP32 provisioning image binds the operator key to the part** (#1788),
  so an ESP32-P4 can open an operator session: a `PROVISION=1` image of the
  `hmac-p256` tier writes the tag of the operator key baked into `tfw_plat`,
  right after `PROV_GENKEY` and at every start on a part that has a UDS. It
  changes the tag and the block's CRC and nothing else, and leaves a damaged
  block or one with no operator key alone. No production image links the
  writer. `make esp32-build` bakes the key given as `OPERATOR_PUBKEY=<hex>`.
