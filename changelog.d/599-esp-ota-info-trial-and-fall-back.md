### Added

- **ESP32 OTA_INFO with a trial and a fall-back at once is tested** (#599).
  `test/unit/test_esp_ota_mutate.c` now pins that with the running image on
  trial and the other slot marked invalid, OTA_INFO reports flags 0x05 on
  both slots and the running slot as TRIAL (`src/hal/esp32/hal_ota.c`).
  Test only; the driver is unchanged.
