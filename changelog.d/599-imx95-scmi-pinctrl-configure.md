### Added

- **The i.MX 95 SCMI PINCTRL_SETTINGS_CONFIGURE command is tested byte for
  byte** (#599). `test/unit/test_imx95_scmi.c` builds it with two configs:
  pin, no function, the count in attributes bits 9:2 and each (type, value)
  pair, 28 bytes; and a third config is refused with the caller's message left
  as it was (`src/hal/cortex-m/imx95/scmi.c`). Test only; the driver is
  unchanged.
