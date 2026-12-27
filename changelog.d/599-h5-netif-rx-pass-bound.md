### Added

- **The STM32H5 netif's receive pass bound is tested** (#599).
  `test/unit/test_h5_netif.c` now scripts four dropped frames ahead of a good
  one and pins that one poll reads exactly the ring's four answers and leaves
  the good frame, which the next poll takes and answers
  (`src/hal/cortex-m/stm32h5/hal_eth_netif.c`). Test only; the driver is
  unchanged.
