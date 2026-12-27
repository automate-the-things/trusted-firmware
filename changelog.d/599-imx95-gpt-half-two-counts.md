### Added

- **The i.MX 95 GPT tone divider is tested at its smallest non-zero compare**
  (#599). `test/unit/test_imx95_gpt_half.c` asks for half periods of two and
  three counts on the 24 MHz clock and of two and just under two counts on the
  widest clock: two counts give OCR1 1, three give OCR1 2, under two gives
  OCR1 0 (`src/hal/cortex-m/imx95/gpt.h`). Test only; the driver is unchanged.
