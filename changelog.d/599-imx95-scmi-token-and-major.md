### Added

- **The i.MX 95 SCMI client's header match and clock version gate are tested
  field by field** (#599). `test/unit/test_imx95_scmi.c` answers a command with
  a reply that differs only in its token, then only in its protocol: both are
  refused as not this command's; and CLOCK_CONFIG_SET is two words at version
  2.65535 and three at 4.0 (`src/hal/cortex-m/imx95/scmi.c`). Test only; the
  client is unchanged.
