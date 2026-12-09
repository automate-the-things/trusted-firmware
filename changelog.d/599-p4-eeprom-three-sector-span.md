### Added

- **The ESP32-P4 partition write is tested over three sectors** (#599).
  `test/unit/test_esp_hal_eeprom.c` writes from 100 bytes before the first
  sector boundary to 100 bytes past the second, with the middle sector's bytes
  already in flash: all three sectors are read, only the two ends are erased
  and written, and every byte outside the span is kept
  (`src/hal/esp32/hal_eeprom.c`). Test only; the driver is unchanged.
