### Added

- **The i.MX 95 RGPIO input direction's interrupt mask is tested** (#599).
  `test/unit/test_imx95_hal.c` now pins that setting a pin to INPUT clears
  only its PDDR bit and does so with interrupts masked, as OUTPUT already was
  (`src/hal/cortex-m/imx95/hal_gpio.c`). Test only; the driver is unchanged.
