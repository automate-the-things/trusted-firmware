### Added

- **Ethernet for the Raspberry Pi Pico 2 W** (#1893). `make firmware
  BOARD=rp2350-pico2w ETH=1` builds the image for a W5500 module on SPI0, and
  `ETH_CHIP=w5100` the one for a W5100: MISO GPIO16, chip select GPIO17, SCK
  GPIO18, MOSI GPIO19. An Ethernet image has no PWM on GPIO16. The serial images
  are unchanged. Host-tested; no board has run an Ethernet row.

### Fixed

- **The RP2350's SPI master refuses what it cannot carry out** (#1893). A
  transfer before init, or after an init or a transfer that timed out, returns
  `TFW_ERR_BAD_STATE`, and a chip select on MISO, SCK or MOSI returns
  `TFW_ERR_BAD_PIN`.
