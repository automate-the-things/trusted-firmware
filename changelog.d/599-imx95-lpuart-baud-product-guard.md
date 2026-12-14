### Added

- **The i.MX 95 LPUART baud search's overflow guard is tested** (#599).
  `test/unit/test_imx95_soc_calc.c` now pins that 0x3FFFFFFF on a 0xFFFFFFFF
  clock, the last baud whose product with x4 fits 32 bits, still takes x4
  SBR 1, and that 0x40000000, whose every product wraps, is refused with the
  register untouched (`src/hal/cortex-m/imx95/soc_calc.c`). Test only; the
  driver is unchanged.
