### Added

- **The i.MX 95 RGPIO level and bad-pin order are tested** (#599).
  `test/unit/test_imx95_hal.c` writes levels 2 and 0xFF: each drives the line
  high through PSOR; and a pin past the banks asked for the pull-up is
  TFW_ERR_BAD_PIN, not TFW_ERR_UNSUPPORTED, with no bank's direction written
  (`src/hal/cortex-m/imx95/hal_gpio.c`). Test only; the driver is unchanged.
