### Changed

- **Code comments say what main does** (#1691). `OTA_END` checks the staged
  image and `OTA_ACTIVATE` writes the store's `MARK` (`src/core/ota_stage.c`,
  `docs/ota/architecture.md`, `docs/ota/engineering.md`); `OTA_ACTIVATE` and
  `OTA_CONFIRM` are on the Ethernet allow-list; the network block's DHCP flag;
  the soft root's P-256 identity beside the HMAC one; the FRDM-MCXN947's
  enclave tier; the Pico 2 W's ES256 evidence; the FRDM-IMX95 M7's confirmed
  board id, missing tfw-boot, SCMI pin control on the console pads and the
  page with the A55's addresses; the vault TA's `GENERIC` status; and the
  ESP32 main task's stack size. Comments only: no code changed. The OP-TEE
  engineering page's "Last verified" stamp is back to 2026-11-12, the date
  its measurements were last checked.
