### Added

- **CI builds the TF-M secure image for the STM32H573I-DK** (#608 slice 7). A
  new `tfm-secure` job runs `make tfm-secure BOARD=stm32h573i-dk` in the
  toolchain image on a hosted runner, with its link-map checks (the DICE
  partition in; micro-ecc, our SHA-256 and HMAC and TF-M's Initial Attestation
  out), then `scripts/tfm-secure-check.sh`, which fails BL2 or the secure image
  when it uses more of a flash or RAM region than its link map, taken from the
  platform's flash layout, gives it. The job runs on a pull request that
  changes a TF-M path and nightly; the TF-M fetch is cached by its pins. The
  toolchain image gains `python3-venv` for the build's pinned CMake and Ninja.
  The check skips the ELF headers that GNU ld puts in an image's first LOAD
  segment (BL2's at 0x0c000000, below its first region): they are never
  flashed.
