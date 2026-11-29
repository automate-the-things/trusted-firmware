### Added

- **The i.MX 95 ELE message header is tested to keep each field in its byte**
  (#599). `test/unit/test_imx95_ele_mu.c` builds headers with a size of 0x1FF
  and a command of 0x1C0: only the low byte of each is packed, and the command
  and tag bytes beside them stay as given (`src/hal/cortex-m/imx95/ele_mu.c`).
  Test only; the driver is unchanged.
