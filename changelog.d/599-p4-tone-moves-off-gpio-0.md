### Added

- **The ESP32 tone is tested to take GPIO 0 back when it moves to another
  pin** (#599). `test/unit/test_esp_tone_mutate.c` starts a tone on GPIO 0,
  moves it to GPIO 4 and checks GPIO 0 is reset and released as PWM-driven
  (`src/hal/esp32/hal_tone.c`). Test only; the driver is unchanged.
