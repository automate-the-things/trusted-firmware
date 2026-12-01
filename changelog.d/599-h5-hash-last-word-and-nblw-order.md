### Added

- **The STM32H5 HASH driver's last word and NBLW order are tested** (#599).
  `test/unit/test_h5_hash.c` records the DIN words and STR writes: a message
  ending mid-word sends only its own bytes with zeros after them, never the
  caller's bytes past its length; and NBLW is in STR before the first word and
  again with DCAL, in ST's HAL order (`src/crypto/stm32h5/h5_hash.c`). Test
  only; the driver is unchanged.
