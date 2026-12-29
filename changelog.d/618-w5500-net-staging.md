### Added

- **The simulated 2560 stages an image through a W5500** (Refs #618): `make integration-test-boot` runs the store row's `net` mode on the `ETH_CHIP=w5500` image as well as the W5100 one: the image goes over TCP into the store, tfw-boot installs it, and it boots as a trial. `boot_harness.c` names the controller it drove.

### Fixed

- **Plan 52 matches main** (Refs #618): `docs/plans/52.md` names #618, not the closed #52, as the owner of the ATmega328P store row, and no longer lists `OTA_ACTIVATE` and `OTA_CONFIRM` over TCP as open.