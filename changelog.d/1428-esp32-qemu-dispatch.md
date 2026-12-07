### Changed

- **CI: `esp32-qemu-test` runs on a PR branch by dispatch** (#1428).
  `gh workflow run ci.yml --ref <branch> -f esp32_qemu=true` runs that job alone
  at any ref; every other job skips, the full tier stays off, and the gate job
  passes iff `esp32-qemu-test` succeeded. A dispatch without the input is unchanged.
- **CI: the esp32_qemu dispatch reports under `ESP32 QEMU dispatch verdict`,
  never `CI Gate`** (#1428), so it posts no check that could stand in for a PR's
  required `CI Gate`; every other event keeps the name `CI Gate`.
