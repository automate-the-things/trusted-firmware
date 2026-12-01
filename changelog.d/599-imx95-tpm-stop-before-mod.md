### Added

- **An i.MX 95 TPM counter is tested to be stopped before its period is
  rewritten** (#599, `src/hal/cortex-m/imx95/hal_pwm.c`).
  `test_imx95_tpm` records SC at the MOD write and checks it is 0 when a
  counter left at another period and prescaler is reprogrammed. Test-only: no
  firmware changes.
