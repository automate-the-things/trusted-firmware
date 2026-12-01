### Added

- **The i.MX 95 TPM period is tested past PS 7's reach** (#599).
  `test/unit/test_imx95_tpm_period.c` asks for counts of 0x800001 and
  0xFFFFFFFF: both clamp to PS 7 and MOD 65535, and duty over the clamped
  period is 0x10000, 32896 and 257 counts for 255, 128 and 1
  (`src/hal/cortex-m/imx95/tpm.h`). Test only; the driver is unchanged.
