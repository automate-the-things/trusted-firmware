### Added

- **A host test pins the STM32H5 Ethernet TX copy length** (#599). `test/unit/test_h5_eth_mac.c` sends a 60-byte frame from a longer buffer and pins that the slot holds the 60 bytes and its byte 60 is untouched (`src/hal/cortex-m/stm32h5/hal_eth_mac.c`). Test only; the driver is unchanged.
