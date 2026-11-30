### Added

- **An i.MX 95 SCMI doorbell ring is tested to keep other doorbells
  pending** (#599, `src/hal/cortex-m/imx95/scmi_mu.c`).
  `test_imx95_scmi_mu` now pins that `tfw_scmi_xfer` raises only its own MU
  GCR bit and leaves a bit another channel raised in place. Test-only: no
  firmware changes.
