### Added

- **The i.MX 95 M7 RGPIO is tested at the edges of its banks** (#599).
  `test/unit/test_imx95_hal.c` drives line 31, a bank's last, through PDDR,
  PSOR and PCOR without touching line 0, and drives a pin on port 0 and on
  port 4: each lands in GPIO1 and GPIO5 and in no other bank
  (`src/hal/cortex-m/imx95/hal_gpio.c`, `src/hal/cortex-m/imx95/soc_calc.c`).
  Test only; the driver is unchanged.
