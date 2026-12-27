### Added

- **The i.MX 95 tone's zero hertz on another pin is tested** (#599).
  `test/unit/test_imx95_gpt.c` now pins that a zero-hertz start naming a pin
  other than the sounding one halts the GPT and drives the sounding pin low,
  while the named pin is not made an output and keeps the level its caller
  drove (`src/hal/cortex-m/imx95/hal_tone.c`). Test only; the driver is
  unchanged.
