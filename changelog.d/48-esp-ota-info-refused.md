### Fixed

- **OTA_INFO on the ESP32 port reports a trial layer 0 refused as a refusal**
  (#48). In the boot right after layer 0 refused an unauthorized trial,
  `flags` read `0x01`, an unconfirmed trial's fall-back; it now reads `0x03`,
  as on every other port.
