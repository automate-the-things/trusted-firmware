### Added

- **The STM32H5 PKA abort's BUSY wait bound is tested** (#599).
  `test/unit/test_h5_pka.c` now has its PKA model keep BUSY up for a set number
  of status reads after the abort, and pins that a sign whose PKA stops on the
  last allowed read is re-enabled with d and k wiped, and one still busy a read
  later is left disabled with its RAM untouched
  (`src/crypto/stm32h5/h5_pka.c`). Test only; the driver is unchanged.
