### Changed

- **ESP32 layer 0 keeps its rollback floor in `tfw_floor`** (row #52). Both
  ESP32 partition tables gain an 8 KB `tfw_floor` data partition (subtype
  `0x44`) that holds two CRC-checked copies of the floor. Layer 0 gates each slot
  on that floor and refuses every slot when the floor cannot be read. It raises
  the floor only after it verifies a trial's confirm, and it does so before it
  marks the slot `ESP_OTA_IMG_VALID`. If the floor write fails, the trial is
  not confirmed. The eFuse secure version counts only in builds with
  `TFW_L0_FUSE_FLOOR=1`, which are the `ESP_ANTI_ROLLBACK` targets. The
  bootloader component applies that flag itself. The generated `tfw_l0.cmake`
  only sets it. The partition table checker
  (`scripts/test_esp32_partitions.py`) treats `tfw_floor` as a fifth label
  that layer 0 opens.
