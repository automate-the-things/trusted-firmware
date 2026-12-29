### Changed

- **`TONE` on SDA or SCL after an I2C command is `TFW_ERR_RESERVED_PIN`** (#1806).
  It was `TFW_ERR_UNSUPPORTED`, the answer of an ordinary pin that is not the
  tone pin. `TONE` now answers a pin I2C holds as every other command that drives
  a pin does.
