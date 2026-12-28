### Changed

- **The ESP32 application reads layer 0's floor** (row #52). `OTA_ACTIVATE`
  and `OTA_INFO` read the floor from `tfw_floor` through layer 0's own record
  parser, instead of the eFuse secure version. A damaged or unreadable record
  answers `TFW_ERR_CRC`. On a board whose partition table has no `tfw_floor`,
  they fall back to the eFuse secure version. The application never writes
  the floor: the writer links into the bootloader only.
- **A power cut during the first floor raise no longer bricks an ESP32**
  (#1388). One copy damaged beside an erased one is only left by a cut first
  write, so layer 0 reads it as floor 0 and the next confirm writes it again;
  two damaged copies still refuse every image.
