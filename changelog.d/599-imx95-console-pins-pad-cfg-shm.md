### Added

- **The i.MX 95 console pad request is tested on its channel check and its pad
  configuration** (#599). `test/unit/test_imx95_console_pins.c` clears the
  channel's shared memory: nothing is rung and the call is refused; and sends
  a pad configuration: TX and RX each carry the mux then the configuration's
  own value (`src/hal/cortex-m/imx95/console_pins.c`). Test only; the driver
  is unchanged.
