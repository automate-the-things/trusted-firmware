### Added

- **An ESP32-P4 ADC read that fails is tested to release its pin from the
  tone and PWM** (#599, `src/hal/esp32/hal_adc.c`).
  `test_esp_adc_mutate` makes the converter's read fail and checks the
  channel's pad was still taken off the tone and PWM and the output left
  alone. Test-only: no firmware changes.
