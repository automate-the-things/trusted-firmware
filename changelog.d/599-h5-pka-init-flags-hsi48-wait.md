### Added

- **The STM32H5 PKA init and HSI48 start are tested from a dirty state** (#599).
  `test/unit/test_h5_pka.c` runs the PKA init over a status register still
  holding PROCENDF and the RAM, address and operation error flags: init leaves
  only INITOK; and starts the HSI48 with HSI48ON already set but HSI48RDY not
  yet up: the start waits for RDY, and times out when it never rises
  (`src/crypto/stm32h5/h5_pka.c`). Test only; the driver is unchanged.
