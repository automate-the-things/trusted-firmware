### Added

- **The i.MX 95 tone's stop is tested to acknowledge the GPT compare and to
  leave an idle pin alone** (#599). `test/unit/test_imx95_gpt.c` checks that a
  stop writes OF1 to the status register, that a compare match after the stop
  is still acknowledged without touching the pin, and that a second stop with
  no tone sounding does not drive the last tone pin low
  (`src/hal/cortex-m/imx95/hal_tone.c`). Test only; the driver is unchanged.
