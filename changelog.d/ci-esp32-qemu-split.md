### Changed

- **The ESP32 QEMU Test CI job runs as five matrix legs** (`fail-fast: false`): esp32c3 ota, gate and prov, plus esp32 ota and gate. Together they build every image and run every `qemu_test.py` case that the single 50-minute job did, and each leg runs the same QEMU version check. New make targets `esp32-qemu-test-esp32c3` and `esp32-qemu-test-esp32` take `ESP_QEMU_PART=`. `qemu_test.py` takes `--part=ota,gate,prov`, and with no `--part` it runs everything. `make esp32-qemu-test` still runs both machines in full, one QEMU at a time (Refs #1535).
