### Fixed

- **External store start** (row `device-capabilities`). A board whose store
  chip select has no digital port reports the store unsupported and leaves the
  SPI bus off, its pins free and every other chip select undriven. No board
  here has such a pin.
- **SPI pins of an Ethernet image** (row `device-capabilities`). The API page
  says when an Ethernet image without an external store takes the SPI pins:
  once a valid network configuration loads, not at boot.
