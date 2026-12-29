### Changed

- **CI builds and runs the `TZ=1` TrustZone-M split** (#608):
  `make integration-test-cortex-m` now ends with
  `make tz-firmware BOARD=nucleo-h563zi` and
  `make integration-test-cortex-m-tz`, so a change that breaks the SAU and
  NSC fixture fails the Cortex-M job.
