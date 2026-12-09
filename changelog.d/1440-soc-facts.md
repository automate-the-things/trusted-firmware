### Changed

- **i.MX 95 M7 SoC facts cite their source** (row `imx95`, Refs #1440).
  The GPIO1 to GPIO5 and TPM bases now cite the board's device-tree read
  (`docs/multi-arch/imx95-design.md` section 9.4.1). `soc_regs.h` and
  `board_profile.h` say which facts are confirmed, including the LPUART7
  console and the SCMI channel. Every fact still marked TO CONFIRM points to
  slice 9 of `docs/plans/1440.md`, which lists them. No value changed.
