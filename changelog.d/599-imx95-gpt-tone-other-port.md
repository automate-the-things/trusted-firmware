### Added

- **The i.MX 95 tone is tested moving to the same bit on another port** (#599).
  `test/unit/test_imx95_gpt.c` moves a sounding tone from GPIO port 1 bit 1 to
  port 2 bit 1: the old pin is driven low, the new one (even one left high) is
  driven low and its first compare drives it high
  (`src/hal/cortex-m/imx95/hal_tone.c`). Test only; the driver is unchanged.
