### Changed

- **A `ci:full` pull request runs the Integration tier only when it touches
  what that tier builds** (#1492). `INTEGRATION_PATTERN` in `ci.yml` now
  names the integration test tree, the AVR firmware sources and boards, the
  `sdk/`, `xkms/` and `tools/` modules, `Makefile` and `mk/`, the scripts the
  job calls, the image inputs and `ci.yml` itself; a docs-only or
  Cortex-M/ESP32 HAL diff skips it. The merge queue still runs the full tier.
