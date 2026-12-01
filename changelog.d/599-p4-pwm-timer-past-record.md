### Added

- **An ESP32-P4 PWM timer past the record is tested to be configured on every
  write** (#599). `test/unit/test_esp_pins.c` makes two good writes on timer
  LEDC_TIMER_MAX with the low-speed mode and checks each reaches
  ledc_timer_config once, so a record bound that takes LEDC_TIMER_MAX in is
  caught (`src/hal/esp32/hal_pwm.c`). Test only; the driver is unchanged.
