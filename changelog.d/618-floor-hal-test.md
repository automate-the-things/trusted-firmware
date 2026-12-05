### Added

- **Host tests for the ESP32 bootloader's real layer 0 floor store** (#618).
  `test_boot_hal_esp32_mutate` now drives `tfw_l0_floor_read` and
  `tfw_l0_floor_write` in `boot/hal/esp32/boot_hal_esp32.c`, not the
  stand-ins: copy A is read from the `tfw_floor` partition's offset 0 and
  copy B one `TFW_BOOT_FLOOR_COPY_SPAN` on, and a write erases and writes
  only its own copy. A missing partition, one smaller than two copies, one
  off a sector boundary, or a near-match label (`tfw_floo`, `tfw_floor_old`)
  fails closed with `TFW_ERR_CRC`, never floor 0, and writes nothing. A
  failed flash read, erase or write returns `TFW_ERR_INTERNAL`, never
  floor 0, and leaves the other copy as it was.
