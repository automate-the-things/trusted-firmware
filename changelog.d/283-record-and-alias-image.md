### Added

- **The `mps2-an505` image carries the security-event record's digest in its
  alias certificate** (#283). A board that names `ALIAS_CERT` in
  `BOARD_FEATURES_ON` links the alias certificate and `ATTEST_CSR` on the soft
  tier, and the emulated `mps2-an505` names it beside the record it keeps, so
  its claims set is version 2. Its QEMU wire run takes a certificate, reads the
  record back and compares the digest, before and after a reported signal
  (`TestFirmwareAliasCarriesTheRecordDigest`), and now runs the certificate and
  CSR rows its image serves. No other board's image changes.
