### Fixed

- **`OTA_ACTIVATE` on the ESP32 wants the whole sealed image uploaded** (#618).
  An upload that ends after the trailer but before the signature sector's end
  answers `TFW_ERR_RANGE`, where it was accepted and the rest could be an
  earlier upload's. So does an envelope length of 0 or above 320, which the
  bootloader refuses.
- **`OTA_INFO` on the ESP32 finds where the staged image ends before it reads
  its description and digest** (#618). Its answers are the same.
