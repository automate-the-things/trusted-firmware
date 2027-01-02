### Added

- **`OTA_CONFIRM` and `OTA_INFO` over the PSA Firmware Update API.** The update
  adapter for a board whose secure side is TF-M keeps a record of the last
  update in internal trusted storage. After a reset a host tells a running
  trial, a confirmed update, a reverted trial and a refused image apart.
  `OTA_CONFIRM` accepts the image only after the image key's authorization names
  it. `OTA_ACTIVATE` takes mode 1 as well as mode 0. (#1692)
- **The adapter's anti-rollback floor is the last confirmed image's number.**
  `OTA_END` refuses an image below it, one more than 16 above it, one above the
  build's `TFW_FWU_COUNTER_MAX`, and one whose MCUboot header version is not its
  security counter. A floor or a record that cannot be read is an error, and
  nothing is installed. (#1692)
