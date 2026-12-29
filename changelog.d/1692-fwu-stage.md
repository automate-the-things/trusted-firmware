### Added

- **An OTA stager over the PSA Firmware Update API** (#1692). `src/tz/ota_fwu_psa.c`
  answers `OTA_BEGIN`, `OTA_DATA`, `OTA_END` and `OTA_STATUS` for a board whose
  secure side is TF-M: the image goes to the update service, and the envelope and
  the trailer stay in RAM. A session that fails, and an unfinished one found at
  boot, drop their candidate. The host suite runs it against a fake of the
  service; no image links it yet.
