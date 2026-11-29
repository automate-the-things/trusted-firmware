### Added

- **The i.MX 95 TPM PWM is tested off the 24 MHz root and against a stray
  clock mode** (#599). `test/unit/test_imx95_tpm.c` leaves the counter in
  CMOD 3 at the right prescaler and MOD: the write stops it and sets CMOD 1;
  and a 200 MHz TPM clock gets prescaler 2 in SC with MOD 49999
  (`src/hal/cortex-m/imx95/hal_pwm.c`). Test only; the driver is unchanged.
