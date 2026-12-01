### Added

- **The STM32H5 Ethernet MAC reset's zero budget is tested** (#599).
  `test/unit/test_h5_eth_mac.c` now pins that a soft reset given no spins
  returns -1 with DMAMR.SWR still set before the DMA's first tick, so a budget
  of 0 is never read as no limit (`src/hal/cortex-m/stm32h5/hal_eth_mac.c`).
  Test only; the driver is unchanged.
