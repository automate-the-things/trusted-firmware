### Added

- **The ESP32-P4 self-check's ADC and 1-Wire console lines are tested for
  their numbers** (#599). `test/unit/test_esp_selfcheck.c` now pins that the
  hal_adc line prints the read's status and raw value (`status 0, raw 4095`;
  `status 9, raw 1234`) and the hal_bus_1wire line prints the presence then
  the byte read (`presence (0 expected) 1, byte read 90`), not only PASS or
  FAIL (`src/hal/esp32/hal_selfcheck.c`). Test only; the driver is unchanged.
