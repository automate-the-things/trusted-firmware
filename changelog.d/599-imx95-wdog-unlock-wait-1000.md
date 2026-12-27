### Added

- **The i.MX 95 watchdog's unlock wait is tested at its bound** (#599).
  `test/unit/test_imx95_hal.c` now pins that an unlock window opening on the
  1000th CS read still takes TOVAL and CS, and one opening on the 1001st is
  refused with TOVAL kept (`src/hal/cortex-m/imx95/hal_soc.c`). Test only; the
  driver is unchanged.
