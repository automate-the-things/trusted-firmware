### Changed

- **The OTA documents say what the ESP32 does for `OTA_CONFIRM`** (row `ota`,
  #618). `docs/ota/api.md`, "ESP32": the application writes the confirm
  request to `tfw_auth` and stays on trial; layer 0 verifies it at the next
  reset and writes the entry `VALID`; ESP-IDF's bootloader, not the
  application, raises the eFuse floor where anti-rollback is on. The
  `OTA_CONFIRM` `TFW_ERR_INTERNAL` row and the `hal_ota.c` citations name
  symbols, not line numbers. `docs/ota/engineering.md`: row 26 done with the
  layer-0 and `test_esp_ota.c` cases, remaining slice 6 done as built in
  layer 0, and the `hal_ota.c` files line. Documentation only.
