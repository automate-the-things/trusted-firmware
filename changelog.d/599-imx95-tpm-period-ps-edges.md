### Added

- **The i.MX 95 TPM period is tested at its prescaler edges** (#599).
  `test/unit/test_imx95_tpm_period.c` asks for 0x1FFFF counts: PS 1 and MOD
  65534, the half truncated, not PS 2; and for 0x3FFFFF and 0x400000 counts:
  PS 6 with MOD 65534, then PS 7 with MOD 32767
  (`src/hal/cortex-m/imx95/tpm.h`). Test only; the driver is unchanged.
