### Added

- **An ESP32-P4 PWM release of GPIO 0 is tested** (#599,
  `src/hal/esp32/hal_pwm.c`). `test_esp_pwm_mutate` now pins that
  `tfw_esp_pwm_release(0)` clears the driven bitmap's first bit and leaves
  pin 1 driven. Test-only: no firmware changes.
