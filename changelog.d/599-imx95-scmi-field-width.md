### Added

- **The i.MX 95 SCMI header and word reader are tested at their edges** (#599).
  `test/unit/test_imx95_scmi.c` builds headers with a message id, type and
  protocol past their widths: each keeps its own bits and none reaches its
  neighbour; and a response whose length covers only three bytes of a word
  reads that word as short, leaving the caller's value as it was
  (`src/hal/cortex-m/imx95/scmi.c`). Test only; the driver is unchanged.
