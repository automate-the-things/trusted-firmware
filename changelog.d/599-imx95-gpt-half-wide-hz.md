### Added

- **The i.MX 95 tone divider is tested past 2^31 Hz** (#599).
  `test/unit/test_imx95_gpt_half.c` checks that a tone of 0x80000001 Hz or
  more is a half period under one count, PR 0 and OCR1 0, at the 24 MHz clock
  and at the widest clock, so the doubled tone does not wrap to a low one
  (`src/hal/cortex-m/imx95/gpt.h`). Test only; the driver is unchanged.
