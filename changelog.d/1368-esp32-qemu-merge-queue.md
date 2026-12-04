### Changed

- **ESP32 QEMU Test runs in the merge queue, not on the push to main** (#1368).
  CI's `esp32-qemu-test` job runs on a merge_group run whose queued change
  touches an ESP32 path (the filter `esp32-build` uses), and in the nightly
  tier; it no longer runs on a push to main or on a pull request. A push whose
  commit the merge queue already proved can then skip its heavy jobs without
  losing the ESP32 QEMU proof. CI Gate fails a queue run that touched an ESP32
  path when the job is skipped, fails or is cancelled.
