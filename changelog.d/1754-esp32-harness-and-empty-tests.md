### Changed

- **The ESP32 QEMU harness reads OTA_INFO and layer 0's verified lines in one
  place each** (#1754), and `wirecheck -ota` parses OTA_INFO with the SDK.
- **The no-op stand-ins' tests assert what the calls leave alone** (#1754):
  the watchdog, the reset, the application and the staged image.
