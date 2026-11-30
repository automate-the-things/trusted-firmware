### Added

- **The i.MX 95 watchdog's reconfiguration wait bound is tested** (#599).
  `test/unit/test_imx95_hal.c` now keeps the unlock window shut past both
  waits and pins that the CS.RCS wait reads CS exactly 1000 times, then
  returns with CS and TOVAL refused and TOVAL kept
  (`src/hal/cortex-m/imx95/hal_soc.c`). Test only; the driver is unchanged.
