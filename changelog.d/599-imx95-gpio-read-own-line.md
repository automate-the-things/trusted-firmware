### Added

- **An i.MX 95 GPIO read is tested with the rest of its bank high** (#599).
  `test/unit/test_imx95_hal.c` reads lines 0 and 1 of GPIO2 with every other
  line high and low: each read is 0 or 1, the pin's own PDIR bit alone
  (`src/hal/cortex-m/imx95/hal_gpio.c`). Test only; the driver is unchanged.
