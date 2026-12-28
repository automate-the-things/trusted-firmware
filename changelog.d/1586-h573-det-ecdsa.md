### Fixed

- **The STM32H573I-DK secure image signs `ATTEST`** (#1586). Its TF-M build
  (`profile_medium`) left out deterministic ECDSA, which the DICE partition
  signs with, so every `ATTEST` answered `TFW_ERR_CRYPTO`. `scripts/tfm-build.sh`
  now passes `src/tz/tfm/crypto_extra_config.h` to every secure image, not only
  the an521 QEMU smoke's. The fixed image has not yet run on the board; its
  size with the extra configuration is not measured here, CI's tfm-secure job
  measures it.
