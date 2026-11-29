### Added

- **The i.MX 95 LPUART baud search is tested at its lowest ratio and past 2^32
  in its tolerance check** (#599). `test/unit/test_imx95_soc_calc.c` asks
  6 Mbaud of 24 MHz (x4, both edges, the lowest ratio) and 8 Mbaud (refused:
  x3 is not tried), and asks 143165577 baud of a 4294967295 Hz clock, whose
  3 % bound passes 2^32: taken 1 baud slow, not refused by a wrapped product
  (`src/hal/cortex-m/imx95/soc_calc.c`). Test only; the driver is unchanged.
