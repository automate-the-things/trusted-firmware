### Added

- **A new STM32H5 TCP peer's reply stall bound is tested** (#599).
  `test/unit/test_h5_eth_wire.c` now drops a peer whose reply stalled, stalls
  the next one a whole bound later, and pins that the new peer is reset only
  TFW_H5_WIRE_TX_STALL_MS after its own first refused send
  (`src/hal/cortex-m/stm32h5/hal_eth_wire.c`). Test only; the link is
  unchanged.
