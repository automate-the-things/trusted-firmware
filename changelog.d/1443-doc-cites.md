### Fixed

- **Every test a document cites exists** (Refs #1443). The secure-boot row on
  the CDI cited `test_another_measurement_derives_another_cdi`, and the
  device-capabilities row on SPI cited `test_an_spi_transfer_is_full_duplex`;
  neither existed, so both are written: a measurement one byte apart derives
  another CDI (pinned with Python's `hmac`), and one SPI transfer carries the
  bytes written and answers the bytes read on the same call.
  `hardware-enrollment.md` cites `TestSoftRootEnrollsThroughDeviceAttest01`,
  the Ethernet ADR cites `test_every_id_off_the_list_is_answered_unknown_over_ethernet`,
  and the Ethernet test matrix names the removed hw-test suite as the
  `TestAgainstFirmware*` family it was.

### Added

- **`scripts/doc-cite-check.py`.** Every backticked exact test name in
  `docs/**/*.md` (plans and reference pages excepted) must name a C, Go or
  Python test definition, a test binary's source, or a make target; a miss
  prints `file:line: name` and exits 1. There is no allow-list. Its tests,
  one of which runs it on the tree, run in `make scripts-test`.
