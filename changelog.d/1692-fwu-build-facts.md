### Added

- **The TF-M build states its firmware-update facts** (#1692).
  `scripts/tfm-build.sh` turns TF-M's Firmware Update partition on for
  `arm/mps2/an521`, with the `SWAP_USING_SCRATCH` strategy, and runs the new
  `scripts/tfm-fwu-facts.sh` on that build and the STM32H573I-DK's. The build
  fails, with the fact named, when the partition is off, the upgrade strategy
  cannot revert, the non-secure image is no component of its own, or the
  installed `psa/update.h` lacks a call, a state or the largest write.
