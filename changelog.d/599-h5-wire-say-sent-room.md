### Fixed

- **The STM32H5 wire keeps a diagnostic that fits behind a partly sent one**
  (#599). `tfw_h5_wire_say` in `src/hal/cortex-m/stm32h5/hal_eth_wire.c`
  measured its room as if every byte of a partly sent line were still queued,
  so a line that fit behind what was really left was dropped; it now lets go of
  the bytes the UART ring has taken first. A line that does not fit is still
  dropped whole. Tested in `test/unit/test_h5_eth_wire.c`.
