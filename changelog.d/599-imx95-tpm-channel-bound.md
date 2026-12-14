### Added

- **The i.MX 95 TPM PWM channel bound is tested at both edges** (#599).
  `test/unit/test_imx95_tpm.c` writes and stops the last channel PARAM.CHAN
  reports, and refuses the next one while PARAM's WIDTH field is set, with no
  channel or counter register written (`src/hal/cortex-m/imx95/hal_pwm.c`).
  Test only; the driver is unchanged.
