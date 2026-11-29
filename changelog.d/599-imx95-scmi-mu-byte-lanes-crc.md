### Added

- **The i.MX95 SCMI channel's byte order and CRC are tested** (#599).
  `test/unit/test_imx95_scmi_mu.c` sends a clock id of four different bytes
  and finds each in its own lane of the payload word; and on a CRC channel
  finds the command's CRC-32 in the area and a reply whose CRC does not match
  refused (`src/hal/cortex-m/imx95/scmi_mu.c`). Test only; the driver is
  unchanged.
