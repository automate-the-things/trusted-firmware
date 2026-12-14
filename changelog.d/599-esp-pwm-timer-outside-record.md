### Added

- **The ESP32 PWM timer record's timer bound is tested** (#599).
  `test/unit/test_esp_pwm_mutate.c` now writes three times on a timer outside
  the record in an in-record speed mode and pins that each write configures
  the timer and marks nothing (`src/hal/esp32/hal_pwm.c`). Test only; the
  driver is unchanged.
