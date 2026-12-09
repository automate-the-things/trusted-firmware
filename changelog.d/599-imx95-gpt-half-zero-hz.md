### Added

- **The i.MX95 GPT tone divider is tested for a zero tone and a zero clock**
  (#599). `test/unit/test_imx95_gpt_half.c` asks for 0 Hz at the board clock
  and the widest clock, and for 1 Hz and 65535 Hz from a zero clock: each
  writes PR 0 and OCR1 0 over the caller's values
  (`src/hal/cortex-m/imx95/gpt.h`). Test only; the header is unchanged.
