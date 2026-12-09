### Added

- **i.MX 95 M7: the install-time OTA gate** (#1440). `OTA_ACTIVATE` checks the staged image with `tfw_imx95_ota_gate` (trailer v1 with board id 0x41, the SUIT manifest gate, the signed span under the pinned image key); the board's firmware does not stage images under `CRYPTO=ele` yet.
