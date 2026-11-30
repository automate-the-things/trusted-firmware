### Added

- **The ESP32-P4 SPI self-check's settings and bytes are tested** (#599).
  `test/unit/test_esp_selfcheck.c` records what the check passes to the SPI
  HAL and checks mode 0, 1 MHz, MSB first and the two bytes a5 5a
  (`src/hal/esp32/hal_selfcheck.c`). Test only; the driver is unchanged.
