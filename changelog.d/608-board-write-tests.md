### Changed

- **`make tfm-flash` on a record with TZEN off names the board page's step**
  (#608). A lane may set TZEN on this development board, so the refusal says
  so, and the `make board-record` it asks for keeps the `CM_FLASH_TOOL` of the
  write, whose record it reads.

### Fixed

- **No text given as `TFW_HW_DEVICEID`, `TFW_HW_APP_REFERENCE` or
  `TFW_HW_CRI_DIGEST` is run by make** (#608). `make hw-test` and `make
  hw-enroll` already ignored such a value, but make expanded it first.
- **The attestation rows of `make hw-test` refuse a certificate that does not
  declare ECDSA with SHA-256** (#608), the algorithm its signature is checked
  as.
- **The TF-M write on the STM32H573I-DK's page names `CM_FLASH_TOOL=pyocd`**
  (#608), the tool its first step takes the record with. The default tool's
  write refused that record.
- **`make help` prints the whole `tfm-layout` line** (#608).

### Added

- **The board-write tests cover the NUCLEO-H563ZI, and `make boot-flash`
  without a factory record on every board** (#608).
- **`make xkms-e2e-soft` runs the tests of the DeviceID key a chain names, and
  of the enrolment run's refusal of `PORT=tcp:<addr>`** (#608).
