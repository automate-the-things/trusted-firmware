### Added

- **The STM32H5 RMII pin setup is tested to leave the other pins alone**
  (#599). `test/unit/test_h5_eth_mdio_regs.c` fills GPIO banks A, C and G
  with a known mode, speed, pull and alternate function, runs the Ethernet
  init and checks that only the nine RMII pins change
  (`src/hal/cortex-m/stm32h5/hal_eth_mdio.c`). Test only; the driver is
  unchanged.
