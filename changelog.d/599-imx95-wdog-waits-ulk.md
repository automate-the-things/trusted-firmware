### Added

- **The i.MX 95 watchdog configuration is tested against a late unlock
  window** (#599). `test/unit/test_imx95_hal.c` opens CS.ULK only on the
  third CS read and checks TOVAL and CS still take
  (`src/hal/cortex-m/imx95/hal_soc.c`). Test only; the driver is unchanged.
