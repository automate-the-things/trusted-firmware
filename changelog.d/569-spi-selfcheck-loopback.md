### Added

- **The ESP32-P4 bench self-check's SPI transfer reads back the bytes it
  sent** (Refs #569). For the checked transfer the GPIO matrix routes SPI2's
  MISO input signal to the MOSI pad, so no jumper is needed; the check passes
  only when the transfer succeeds and `a5 5a` comes back, then routes MISO
  back to its own pad. It shows the controller and the MOSI pad, not the MISO
  pad or a peripheral, which `TestFirmwareSPILoopback` covers with a jumper.
  It has not run on a board.
