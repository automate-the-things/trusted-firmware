### Added

- **The ESP32 Ethernet start's positive error codes are tested** (#599).
  `test/unit/test_esp_eth_mutate.c` now fails each call the start checks with
  ESP_ERR_INVALID_ARG and pins that the start stops there and says so once,
  and that a link-up whose address read fails that way logs nothing
  (`src/hal/esp32/hal_eth.c`). Test only; the driver is unchanged.
