### Added

- **An STM32H5 RNG seed error is tested to be recovered with one CONDRST
  pulse** (#599, `src/hal/cortex-m/stm32h5/hal_rng.c`).
  `test_stm32h5_rng` counts CONDRST on RNG_CR and checks a seed error pulses
  it once and a clock error alone not at all. Test-only: no firmware changes.
