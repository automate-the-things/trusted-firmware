### Added

- **The i.MX 95 SCMI channel's copy bounds are tested** (#599).
  `test/unit/test_imx95_scmi_mu.c` now pins that a command filling the
  channel's room leaves the next shared-memory word untouched and that a reply
  fills the caller's buffer only to its length
  (`src/hal/cortex-m/imx95/scmi_mu.c`). Test only; the driver is unchanged.
