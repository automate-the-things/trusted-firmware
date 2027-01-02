### Fixed

- **The first `I2C_XFER` keeps a secure element's bus rate** (#1754): when an
  element answered at boot, the transfer starts I2C at `TFW_ELEMENT_I2C_HZ`, no
  longer at `TFW_I2C_DEFAULT_HZ`. The two are equal unless a board profile sets
  them apart.
- **The I2C pin query answers 0 for 0xFF** (#1754) on a board whose profile
  names no SDA and SCL, also once I2C is on. The SPI pin query does the same on a
  board whose profile names no MOSI, SCK and SS.
- **When each bus starts** (#1754): the user guide and the `tfwctl` help said
  that I2C starts at boot. Both buses are off until their first use.
- **What `TONE` answers** (#1754): the API page now says that the busy rule is the
  tone pin's alone, and that a build without `TONE` answers
  `TFW_ERR_UNKNOWN_CMD`.
