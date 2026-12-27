### Added

- **The STM32H5 tfw-wire link's over-claiming send is tested** (#599).
  `test/unit/test_h5_eth_wire.c` now has its send stand-in claim more bytes
  than it was handed, and pins that the reply batch is emptied and no more, no
  stall or reset follows, and the next reply goes out alone
  (`src/hal/cortex-m/stm32h5/hal_eth_wire.c`). Test only; the driver is
  unchanged.
