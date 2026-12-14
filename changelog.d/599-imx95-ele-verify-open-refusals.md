### Added

- **The i.MX 95 ELE signature-verification open's refusals are tested**
  (#599). `test/unit/test_imx95_ele_mu.c` now pins that a refusal rated
  other than unknown handle is a status error with the handle untouched,
  and that an unknown-handle refusal is a session error even when the
  caller passes no status word (`src/hal/cortex-m/imx95/ele_mu.c`). Test
  only; the driver is unchanged.
