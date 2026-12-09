### Added

- **The ESP32 byte link's read of a replacing host is tested** (#599).
  `test/unit/test_esp_uart_mutate.c` now pins that a host replacing one quiet
  for the window has its waiting bytes read in the poll that takes it, in
  order, and none of the old host's (`src/hal/esp32/hal_uart.c`). Test only;
  the driver is unchanged.
