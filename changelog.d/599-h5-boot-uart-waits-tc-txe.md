### Added

- **The STM32H5 tfw-boot UART's TC and TXE waits are tested** (#599).
  `boot/hal/cortex-m/stm32h5/test/test_boot_h5_uart.c` now sets each flag from
  a timer signal while the call spins, and pins that the hand-over leaves CR1
  and BRR as init set them until TC sets and that tx stores nothing until TXE
  sets (`boot/hal/cortex-m/stm32h5/boot_uart.c`). Test only; the driver is
  unchanged.
