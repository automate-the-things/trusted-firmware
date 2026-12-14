### Added

- **The i.MX 95 TPM PWM is tested against a counter and a channel left set up
  by someone else** (#599). `test/unit/test_imx95_tpm.c` starts a write with
  the counter running at the right MOD but prescaler 3: it is stopped and set
  back to prescaler 0; and with a channel left in another mode (MSA, both ELS
  bits, interrupt enable): it is written whole as edge-aligned high-true PWM
  (`src/hal/cortex-m/imx95/hal_pwm.c`). Test only; the driver is unchanged.
