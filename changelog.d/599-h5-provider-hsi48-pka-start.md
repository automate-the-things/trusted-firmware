### Added

- **The STM32H5 crypto provider's start order is tested** (#599).
  `test/unit/test_h5_crypto_provider.c` records what tfw_crypto_init starts
  and where: the HSI48 first, at the RCC block, then the PKA, at
  GPIOA + 0xA2000, once each (`src/crypto/stm32h5/provider.c`). Test only;
  the provider is unchanged.
