### Fixed

- **An ESP32 OTA session after a refused trial is no longer read as an
  install pending** (#48). In the boot after layer 0 refused a trial, a new
  image staged into the same slot read as already activated: its authorized
  `OTA_ACTIVATE` answered `BAD_STATE` and `OTA_BEGIN` was refused until the
  next reset.
