### Fixed

- **The ADR and design pages say what the code builds** (#1691). The Cortex-M
  and multi-arch board ADRs and the `stm32h5` SPEC line describe the boards,
  tiers and regions the build has. The OTA image-format ADR names the
  `BOOT_SUPPORTED` rows each AVR board boots, the 2560's region and RAM
  budget, the 328P's budget and its build without PREV, the confirm request
  tfw-boot settles at reset, the activation answers and the serial-only
  `OTA_INFO`. The Ethernet ADRs and test matrix give the allow-list the link
  admits. The ESP32-P4 page gives layer 0's version and anti-rollback checks
  and its keys, and the i.MX 95 page its SoC drivers and SCMI channel. Dates,
  rulings and change history are taken out of the body text.
