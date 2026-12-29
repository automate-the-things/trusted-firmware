### Fixed

- **`tfwprov` names both parts that answer `PROV_INFO` with `UNSUPPORTED`**
  (row device-provisioning). `--dry-run`, `--verify` and `--commit` printed
  `eFuse UDS, no secure element` for an element with older firmware too. The
  tier line and the refusal of `--config` now name both parts.
- **`tfwprov --write-pubkey` refuses a slot that holds no public key before it
  opens the port**. It takes `--slot 2` and `--slot 15`. Any other slot went to
  the part, which refused it untouched, and the error said that the slot's
  content was unknown.
- **`make boot-flash` refuses a `BOOT_FLASH_ISP` that `boot-provision-uds` did
  not set**. The variable replaces the programmer that `ISP_PROG` and
  `ISP_PORT` name, and a value left in the environment was taken as it was.
