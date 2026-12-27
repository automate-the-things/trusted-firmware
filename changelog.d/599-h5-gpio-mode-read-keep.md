### Added

- **An STM32H5 gpio mode and read are tested to write only their own
  registers** (#599). `test/unit/test_stm32h5_gpio.c` switches an
  alternate-function pin to output: its output latch, speed and AFRH stay as
  they were and no BSRR is written; and a read of pin 15 is IDR bit 15 with
  the clock, MODER and BSRR untouched (`src/hal/cortex-m/stm32h5/hal_gpio.c`).
  Test only; the driver is unchanged.
