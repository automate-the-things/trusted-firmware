### Added

- **CI boots the DICE partition on QEMU mps2-an521** (#608 slice 9a, the
  plan's Q4). The tfm-secure job builds TF-M's own `arm/mps2/an521` platform
  with the partition and its development inputs, builds the non-secure smoke
  image `test/tfm/ns_dice_smoke` against the build's `api_ns` export, and boots
  BL2, the secure image and the smoke image with `scripts/tfm-qemu-run.sh`.
  The smoke calls `DEVICEID_PUB` and `ATTEST` through `psa_call`; the step
  passes only on `tfw-dice-smoke: PASS`, with the DeviceID key equal to the one
  `make tfm-smoke-expected` derives on the host from the same inputs. No
  platform code of ours and no TF-M patch. `scripts/test_tfm_qemu_run.py`
  tests the run script with a stub QEMU. TF-M's profile_medium has no
  deterministic ECDSA, which the partition signs with, so for this smoke build
  only (`arm/mps2/an521`) `scripts/tfm-build.sh` appends
  `src/tz/tfm/crypto_extra_config.h` to the TF-PSA-Crypto configuration; the
  STM32H573I-DK secure image is unchanged.
