### Changed

- **The ESP32 HAL has one copy of three helpers** (#1754, `src/hal/esp32/`).
  `tfw_esp_pad_release` (`hal_esp32.h`) ends a pin's tone and PWM records for
  the ADC, SPI, 1-Wire and MODE paths. `hal_uds.h` holds the random fill under
  the ADC lock and the lookup of the UDS's eFuse key block, which the
  `hmac-p256` tier and its provisioning backend both call. No behaviour
  changes.
