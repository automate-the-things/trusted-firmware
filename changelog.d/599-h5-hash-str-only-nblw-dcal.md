### Added

- **The STM32H5 HASH driver's STR writes are tested whole** (#599).
  `test/unit/test_h5_hash.c` now checks, at every message length to 140 bytes,
  that both STR writes are exactly the last word's valid bits and then those
  bits with DCAL, so no bit of the length reaches STR's reserved bits
  (`src/crypto/stm32h5/h5_hash.c`). Test only; the driver is unchanged.
