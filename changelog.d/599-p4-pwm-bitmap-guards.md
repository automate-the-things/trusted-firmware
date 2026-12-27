### Added

- **An ESP32-P4 GPIO off the PWM driven-pin bitmap is tested to touch no other
  pin** (#599). `test/unit/test_esp_pwm_mutate.c` drives pins 0 and 63, then
  asks about and releases GPIO -1 and 64: neither is reported driven, and pins
  0 and 63 stay driven (`src/hal/esp32/hal_pwm.c`). Test only; the driver is
  unchanged.
