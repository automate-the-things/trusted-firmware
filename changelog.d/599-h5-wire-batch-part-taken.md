### Added

- **The STM32H5 TCP wire's partly drained reply batch is tested** (#599).
  `test/unit/test_h5_eth_wire.c` now has TCP take part of a full reply batch,
  and pins that the next byte is taken at once and the whole reply goes out in
  order with no reset (`src/hal/cortex-m/stm32h5/hal_eth_wire.c`). Test only;
  the driver is unchanged.
