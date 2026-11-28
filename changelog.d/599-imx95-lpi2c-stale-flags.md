### Added

- **The i.MX 95 LPI2C master is tested against state left from before** (#599).
  `test/unit/test_imx95_lpi2c.c` starts a write with a NACK already in MSR,
  which is cleared and the write goes out whole; and re-inits a halted master
  with a command still queued, which the reset drops so it never reaches the
  bus (`src/hal/cortex-m/imx95/hal_bus.c`). Test only; the driver is unchanged.
