### Fixed

- **The ESP32-P4 keeps its SPI device when the driver will not remove it**
  (#48). New SPI settings whose device remove the driver refused were reported
  TFW_OK and the device handle dropped, so the next transfer attached another
  device and each such change leaked one of the bus's device slots. The init is
  now TFW_ERR_INTERNAL and the device and its settings are kept.
