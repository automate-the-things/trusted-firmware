### Changed

- **The OTA documents say where the ESP32 floor lives** (row #52). The SPEC
  row, `docs/ota/README.md`, `docs/ota/engineering.md` and the ESP32-P4 board
  page now state that layer 0 keeps the floor in `tfw_floor` and raises it only
  after it verifies a confirm, that ESP-IDF's eFuse anti-rollback runs on the
  esp32c3 QEMU machine only, and that the fuse-backed floor stays behind
  `TFW_L0_FUSE_FLOOR`, off by default. `docs/ota/user.md` gains "The ESP32
  floor", with recovery from two damaged copies by a serial erase of
  `tfw_floor`. The board page says a board flashed before takes the floor by
  one serial reflash of bootloader, table and application.
