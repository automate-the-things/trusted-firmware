### Added

- **An RMT end marker in a symbol's first half is tested to end the
  capture** (#599, `src/hal/esp32/hal_pulse_rmt.c`).
  `test_esp_pulse_rmt` now feeds a zero first-half duration and checks the
  capture keeps the intervals before it and takes nothing from the symbol's
  second half. Test-only: no firmware changes.
