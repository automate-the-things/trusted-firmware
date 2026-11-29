### Added

- **The i.MX 95 LPUART divisor is tested at the BOTHEDGE edge and for fast
  divisors** (#599). `test/unit/test_imx95_soc_calc.c` pins BOTHEDGE set at a
  ratio of 7 and clear at 8, 115200 baud at 24 MHz as x26 SBR 8, and a divisor
  3.0 % fast accepted while 3.1 % fast is refused with the register untouched
  (`src/hal/cortex-m/imx95/soc_calc.c`). Test only; the driver is unchanged.
