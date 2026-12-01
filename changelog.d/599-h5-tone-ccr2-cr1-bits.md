### Added

- **The STM32H5 tone's compare value and timer control bits are tested**
  (#599). `test/unit/test_stm32h5_tone.c` starts a tone over a stale TIM3 CCR2
  above the new reload and sees it zeroed before the counter runs, and starts
  and stops with ARPE set in CR1 and sees only CEN move
  (`src/hal/cortex-m/stm32h5/hal_tone.c`). Test only; the driver is unchanged.
