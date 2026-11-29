### Added

- **The i.MX 95 ELE delete-key layout is tested at its limits** (#599).
  `test/unit/test_imx95_ele_mu.c` sends a delete whose strict flag sits at
  bit offset 24, the top byte, and one whose request and response are both
  14 words, the most the client takes, with the handle in the word before
  the CRC: both are sent whole with the right CRC, not refused as bad
  layouts (`src/hal/cortex-m/imx95/ele_mu.c`). Test only; the driver is
  unchanged.
