### Fixed

- CI: the PR-tier ESP32 Build job's ceiling is 56 minutes, not 30. A runner with no copy of the
  esp32 image builds it first (about 22 min), and the 30-minute ceiling, sized for the firmware
  build alone, cancelled every such run (#1366, #1391, #1400). The new ceiling is
  ceil(1.5 x the cold-run p95), as ci-standard.md §12 sets.
