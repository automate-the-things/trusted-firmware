### Added

- **An SPI master for the Raspberry Pi Pico 2 W** (#1893). `pl022.c` drives the
  RP2350's SPI0 on GPIO16 to GPIO19, polled, with a bound on every wait, and
  drives the chip select as a GPIO so it stays low for a whole transfer. It is
  built only with `TFW_CM_SPI`, which the Ethernet rows set: every other image
  answers SPI with `TFW_ERR_UNSUPPORTED`. Host-tested; not run on a board.
