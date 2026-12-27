### Added

- **The i.MX 95 ELE information parse is tested on both bytes of its 16-bit
  fields** (#599). `test/unit/test_imx95_ele_mu.c` parses a buffer whose
  soc_rev and lifecycle have a zero low byte and checks both come back whole,
  with ssm_state its own byte (`src/hal/cortex-m/imx95/ele_mu.c`). Test only;
  the driver is unchanged.
