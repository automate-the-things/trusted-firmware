### Added

- **The ESP32 byte link's zero-byte send is tested** (#599).
  `test/unit/test_esp_uart_mutate.c` now has its send stand-in return 0 with a
  stale errno, and pins that the host is neither heard nor dropped and is
  replaced once quiet for the window (`src/hal/esp32/hal_uart.c`). Test only;
  the driver is unchanged.
