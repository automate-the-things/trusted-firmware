### Changed

- **`tfwprov --write-pubkey` says when the part has no key slots** (row
  device-provisioning). A part whose UDS is an eFuse key (the ESP32's
  `hmac-p256` tier) answers `UNSUPPORTED` to the write. The error now says that
  the part has no public-key slots; it used to name the slot and the status
  only. The exit code, the frames sent and the error for every other answer are
  unchanged. The provisioning steps for this tier are in the package with their
  tests, and no `tfwprov` mode calls them yet.
