### Added

- **`make build` holds the provisioning image of the ATmega328P and the
  ATmega2560 to the board's size budget** (#1895). `CRYPTO=atecc608a
  PROVISION=1` is a `firmware-matrix` row on both boards, and
  `prov-absent-check` asks such a row once, as a jig image. No production
  image changes.
