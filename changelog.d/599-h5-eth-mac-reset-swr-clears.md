### Added

- **The STM32H5 Ethernet MAC soft reset's success path is tested** (#599).
  `test/unit/test_h5_eth_mac.c` now clears DMAMR.SWR from a timer signal while
  the reset spins, and pins that the reset returns 0 with DMAMR's mode bits
  kept (`src/hal/cortex-m/stm32h5/hal_eth_mac.c`). Test only; the driver is
  unchanged.
