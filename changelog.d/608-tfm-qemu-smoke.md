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
  tests the run script with a stub QEMU.

### Fixed

- **The DICE partition's ATTEST failed under TF-M** (#608): TF-M's
  profile_medium has no deterministic ECDSA, so the partition's
  `psa_sign_hash` (RFC 6979, `PSA_ALG_DETERMINISTIC_ECDSA(PSA_ALG_SHA_256)`)
  answered `TFW_ERR_CRYPTO` to every attestation. `scripts/tfm-build.sh` now
  appends `src/tz/tfm/crypto_extra_config.h`, which adds the algorithm, to the
  TF-PSA-Crypto configuration of both TF-M builds.
