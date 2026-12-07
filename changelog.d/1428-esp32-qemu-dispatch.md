### Changed

- **CI: `esp32-qemu-test` runs on any branch by dispatch** (#1428).
  `gh workflow run esp32-qemu-dispatch.yml --ref <branch>` runs ci.yml's
  `esp32-qemu-test` steps at that ref in their own workflow,
  `.github/workflows/esp32-qemu-dispatch.yml`. It posts only the check
  `ESP32 QEMU dispatch`, never `CI Gate`, and `ci.yml` is unchanged.
  `scripts/test_esp32_qemu_dispatch.py` fails when its steps drift from ci.yml's.
