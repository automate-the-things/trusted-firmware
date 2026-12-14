### Added

- **The i.MX 95 tone's interrupt masking is tested** (#599).
  `test/unit/test_imx95_gpt.c` now counts GPT accesses made unmasked and pins
  that tone start and stop program the timer with interrupts masked and leave
  the caller's mask as it was, unmasked or masked
  (`src/hal/cortex-m/imx95/hal_tone.c`). Test only; the driver is unchanged.
