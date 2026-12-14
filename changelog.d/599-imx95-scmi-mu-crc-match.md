### Added

- **The i.MX95 SCMI MU channel's CRC word is tested both ways** (#599).
  `test/unit/test_imx95_scmi_mu.c` has a CRC channel take a reply whose CRC
  matches, and a channel without CRC leave word 3 of the shared memory as it
  found it (`src/hal/cortex-m/imx95/scmi_mu.c`). Test only; the driver is
  unchanged.
