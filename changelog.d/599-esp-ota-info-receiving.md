### Added

- **ESP32 OTA_INFO during a staging session is tested** (#599).
  `test/unit/test_esp_ota_mutate.c` now pins that OTA_INFO on slot 1 while a
  session is still receiving reports RECEIVING, secure_version 0 and a zero
  digest and does not describe the unfinished slot
  (`src/hal/esp32/hal_ota.c`). Test only; the driver is unchanged.
