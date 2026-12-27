### Fixed

- **An image installed by tfw-boot's own serial session can be confirmed**
  (#618). On a board with two slots an application built without the stager
  (`OTA_STAGE=0`) now answers `OTA_INFO`, `OTA_AUTH` and `OTA_CONFIRM`. Before,
  it answered `TFW_ERR_UNKNOWN_CMD`, so its trial always ended in a swap back to
  the previous image. The staging commands and `OTA_ACTIVATE` stay with the
  stager.
