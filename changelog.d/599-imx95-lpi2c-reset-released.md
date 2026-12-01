### Added

- **The i.MX 95 LPI2C init's reset release is tested** (#599).
  `test/unit/test_imx95_lpi2c.c` can now hold the master in reset while
  MCR.RST is set, and pins that init clears it before programming MCFGR1,
  MCCR0 and MFCR, so the prescaler and clock counts land
  (`src/hal/cortex-m/imx95/hal_bus.c`). Test only; the driver is unchanged.
