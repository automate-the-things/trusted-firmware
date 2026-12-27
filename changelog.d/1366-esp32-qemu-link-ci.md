### Changed

- **CI links the three ESP32 QEMU images on every PR** (#1366). The
  esp32-build job now runs `make esp32-build BOARD=esp32-qemu` for the
  esp32c3, esp32c3 provisioning and esp32 images that esp32-qemu-test
  builds, without starting QEMU, so a bootloader or app that no longer fits
  its memory region fails on the PR instead of first on the push to main. The ESP32 Build
  ceiling counts the links too: a cold run is about 46 min, so the job's
  timeout is 69 min (ceil(1.5 x 46)) rather than #1402's 56.
