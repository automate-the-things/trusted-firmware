### Added

- **The i.MX 95 LPI2C status waits are tested on their poll bound** (#599,
  `src/hal/cortex-m/imx95/hal_bus.c`). `test_imx95_lpi2c` now pins that a
  stalled write reads MSR exactly LPI2C_SPIN times in each wait before it
  times out. Test-only: no firmware changes.
