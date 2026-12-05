### Added

- **The ESP32 floor round on QEMU** (row #52). `make esp32-qemu-test` now
  expects floor 2 after the confirmed round on both machines: layer 0 writes
  the confirmed version into `tfw_floor`. On the esp32, which is outside
  `ESP_ANTI_ROLLBACK_TARGETS` and has no eFuse floor, three new rounds start
  from that flash. A release 1 that is staged is refused at `OTA_ACTIVATE`. A
  release 1 written into ota_0 by hand and selected in otadata is refused by
  layer 0, so ota_1 boots. A release 3 trial that is never confirmed leaves
  the floor at 2. wirecheck gains `-activate-fail`, the status that
  `OTA_ACTIVATE` must answer after a valid `OTA_AUTH`.
