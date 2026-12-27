### Added

- **The STM32H5 HSI48 start is tested at its wait bound** (#599).
  `test/unit/test_h5_pka.c` now pins that HSI48RDY rising on the 200000th
  RCC_CR read is in time and one read later is a timeout that leaves HSI48ON
  and the other RCC_CR bits set (`src/crypto/stm32h5/h5_pka.c`). Test only;
  the driver is unchanged.
