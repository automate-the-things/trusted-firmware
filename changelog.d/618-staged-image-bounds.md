### Fixed

- **The ESP32 reads a staged image only as far as it was uploaded** (#618).
  After an upload cut short inside its image, `OTA_INFO` answers
  `TFW_ERR_INTERNAL`, where it could report the digest of the image the slot
  held before, and `OTA_ACTIVATE` answers `TFW_ERR_RANGE` before it reads a
  trailer.
- **`OTA_ACTIVATE` on the ESP32 refuses a secure version above 16** (#618), the
  bits the eFuse has for it, with `TFW_ERR_RANGE` where anti-rollback is on.
- **`OTA_CONFIRM` on the ESP32 answers `TFW_ERR_INTERNAL` when ESP-IDF names no
  running partition** (#618), where it answered `TFW_ERR_BAD_STATE`.
- **`make esp32-build` reads both version numbers as plain text** (#618). A make
  function in `ESP_IMAGE_VERSION` or `ESP_SECURE_VERSION` is refused and never
  run, and an `ESP_IMAGE_VERSION` past the trailer's 32-bit field stops the
  build.
