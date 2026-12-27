### Fixed

- **The ESP32-P4 keeps its I2C bus when the driver will not delete it** (#48).
  A new rate whose bus delete the driver refused was reported TFW_OK and the
  bus handle dropped, so every later transfer failed to make a new bus on the
  same pins and I2C was unsupported until reset. The init is now
  TFW_ERR_INTERNAL and the bus and its rate are kept.
