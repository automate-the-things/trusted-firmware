### Added

- **The i.MX 95 console pad request is tested with pads apart and the
  smallest pad configuration** (#599). `test/unit/test_imx95_console_pins.c`
  routes a TX and an RX pad that are not neighbours, each request carrying its
  own pin id and the mux, and sends a pad configuration of 1 as the second
  config on both, with its CRC (`src/hal/cortex-m/imx95/console_pins.c`). Test
  only; the driver is unchanged.
