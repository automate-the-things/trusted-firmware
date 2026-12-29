### Fixed

- **ESP32 updates are refused before a trial that cannot settle** (#618).
  `OTA_ACTIVATE` answers `TFW_ERR_RANGE` for an image version more than 16 above
  the `tfw_floor` record. On a partition table with no `tfw_floor`, under
  anti-rollback, it refuses an image whose secure version and image version
  differ, which that table's bootloader does not boot.
- **`OTA_INFO` on the ESP32 describes the uploaded image only** (#618). A
  trailer left in the slot by an earlier upload is not reported, and an image
  ESP-IDF cannot read answers `TFW_ERR_INTERNAL`, where the version read 0.
  `OTA_CONFIRM` answers the same for the running image.
- **`make esp32-build` checks both version numbers before a shell sees them**
  (#618). `ESP_IMAGE_VERSION` and `ESP_SECURE_VERSION` are decimal digits with
  no leading zero, or the build stops.
