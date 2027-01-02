### Fixed

- **The first `I2C_XFER` keeps a secure element's bus rate** (#1754): when an
  element answered at boot, the transfer starts I2C at `TFW_ELEMENT_I2C_HZ`, no
  longer at `TFW_I2C_DEFAULT_HZ`. The two are equal unless a board profile sets
  them apart.
