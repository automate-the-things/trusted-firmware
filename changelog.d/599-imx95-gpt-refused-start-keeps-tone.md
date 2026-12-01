### Added

- **The i.MX 95 GPT tone is tested across a refused start and a stopped
  retarget** (#599). `test/unit/test_imx95_gpt.c` refuses a start on a pin
  past GPIO5 while a tone sounds: the timer keeps its compare value, control
  and interrupt enable, and the next match still toggles the sounding pin; and
  starts a tone on a new pin after a stop: the old tone pin, driven high by the
  caller since, is left high (`src/hal/cortex-m/imx95/hal_tone.c`). Test only;
  the driver is unchanged.
