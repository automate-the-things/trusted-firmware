### Added

- **The ESP32 EEPROM's non-ESP_FAIL refusals are tested** (#599).
  `test/unit/test_esp_eeprom_mutate.c` now refuses the partition read, sector
  read, erase and write with ESP_ERR_INVALID_SIZE or ESP_ERR_NOT_SUPPORTED and
  pins that each is TFW_ERR_INTERNAL, leaves the buffer and flash as they were
  and stops before the next step (`src/hal/esp32/hal_eeprom.c`). Test only; the
  driver is unchanged.
