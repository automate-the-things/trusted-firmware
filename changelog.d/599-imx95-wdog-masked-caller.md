### Added

- **The i.MX 95 watchdog is tested from a caller with interrupts masked**
  (#599). `test/unit/test_imx95_hal.c` arms and disarms WDOG5 with PRIMASK
  already set and pins that each configuration is made masked and leaves the
  caller masked (`src/hal/cortex-m/imx95/hal_soc.c`). Test only; the driver is
  unchanged.
