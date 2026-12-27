### Added

- **A host test for the STM32H5 wire diagnostic said mid-reply** (#599).
  `test_h5_wire_transport` now pins, under the real transport, that a
  diagnostic line said while a UART reply is part way out waits for the
  reply's last byte even with room in the UART ring, and then follows the
  whole reply (`src/hal/cortex-m/stm32h5/hal_eth_wire.c`).
  Test-only: no firmware changes.
