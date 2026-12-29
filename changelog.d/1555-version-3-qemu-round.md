### Added

- **A QEMU round for a version 3 image with the event record** (row
  `manifest-device-layers`, #1555 slice 5). `make cortex-m-qemu-v3-wire` builds
  the mps2-an505 image with `ALIAS_UCCS_V3=1` and reads its certificate: the
  `"a6"` digest must be that of the security-event record the device answers,
  and the one layer must be `fw`, with the measurement in the device's own
  evidence. It is part of `make integration-test-cortex-m-wire`.
