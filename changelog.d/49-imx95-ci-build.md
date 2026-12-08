### Added

- **CI builds and arch-lints the FRDM-IMX95 M7 firmware** (Refs #49). The
  cortex-m job gains a `make firmware BOARD=frdm-imx95-m7 CRYPTO=soft` step
  (built and size-checked, never loaded on the board; QEMU models no
  i.MX 95), and `mk/host.mk`'s `LINT_ARCH_RUNS` gains
  `cortex-m:frdm-imx95-m7:imx95`, so `make lint` runs cppcheck over
  `src/hal/cortex-m/imx95/` under the board's own header.
  `scripts/test_ci_crypto_tiers.py` fails if the step is dropped.
