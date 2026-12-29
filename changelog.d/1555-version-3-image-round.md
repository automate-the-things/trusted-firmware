### Added

- **A test round for a real version 3 image** (row `manifest-device-layers`,
  #1555 slice 2). `make integration-test-boot-4` builds the ATmega2560 image with
  `ALIAS_UCCS_V3=1`, runs it under simavr and reads its certificate with the Go
  SDK: the layers must be `fw`, equal to the digest in the build's reference
  CoSWID, then `app`, equal to the evidence the application reports, or 32 zero
  bytes when it reports none. It is part of `make integration-test-boot`.
