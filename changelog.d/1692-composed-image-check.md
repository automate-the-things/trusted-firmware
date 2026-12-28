### Added

- **`OTA_END` over the PSA Firmware Update API checks the image it staged**
  (#1692). The trailer must name this board, must not be below the floor, and must
  give the image's own SHA-256, MCUboot's length of the image, and MCUboot's
  security counter as its version. A refusal drops the candidate. `OTA_BEGIN` now
  refuses a length that is not whole pages, and keeps an upload under way when its
  budget is spent or the service does not answer; `OTA_STATUS` counts the stream
  bytes that successful `OTA_DATA` calls accepted, those of the held tail too, and
  reports a left-over that could not be dropped at boot. No image links the stager
  yet.
