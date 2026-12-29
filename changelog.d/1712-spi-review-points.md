### Fixed

- **SPI pin ownership** (row `device-capabilities`). The Ethernet and
  external-store drivers check that no timer, PWM or tone holds an SPI pin
  before they drive one. An `SPI_XFER` runs with the host's last `SPI_CONFIG`,
  or the defaults, after a driver used the bus with its own settings. A
  refused chip select leaves SPI off on the MPS2 boards. `TONE` on a pin SPI
  holds answers `TFW_ERR_RESERVED_PIN`, not `TFW_ERR_UNSUPPORTED`.

### Changed

- **`tfwsim`** takes the SPI pins at boot, as the firmware with an external
  store does: D10, D11 and D13 answer `TFW_ERR_RESERVED_PIN` from the first
  command. `tfwsim-otaboot` has no store and leaves them free.
