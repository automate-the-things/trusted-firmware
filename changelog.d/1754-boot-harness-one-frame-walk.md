### Changed

- **The tfw-boot simavr harness walks frames in one place** (Refs #1754): `test/integration/simavr/boot_harness.c` has one search for a whole frame, and each lookup keeps only its filter. `run_cycles` is `run_instructions`, which is what it counts, and the network fixture uses RFC 5737 addresses. The checks and their budgets are the same.

### Fixed

- **The harness's `prev` row names the ATmega32U4** (Refs #1754): its comment and its failure text named the ATmega328P, which has no `PREV` restore.
