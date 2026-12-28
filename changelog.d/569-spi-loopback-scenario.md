### Added

- **An SPI loopback scenario for board runs** (Refs #569).
  `TestFirmwareSPILoopback` sends a fixed pattern through `SPI_XFER`, MSB and
  then LSB first, and asserts the bytes read back when the bench declares a
  MOSI-to-MISO jumper with `make hw-test HW_SPI_LOOPBACK=1`; without the
  declaration it skips. Each board's SPI select is named in the test's board
  facts, and the ESP32-P4-POE page gives the wiring and the one-line command.
