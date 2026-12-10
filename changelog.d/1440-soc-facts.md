### Changed

- **The i.MX 95 M7 port cites the board read for its GPIO and TPM bases**
  (Refs #1440). The RGPIO banks GPIO1 to GPIO5 and the six TPM instances are
  at the bases the FRDM-IMX95-PRO's live device tree shows
  (`docs/multi-arch/imx95-design.md` section 9.4.1), so `soc_calc.c`,
  `soc_regs.h`, `tpm.h` and `board_profile.h` no longer mark them TO CONFIRM,
  and `test_imx95_tpm` pins the six bases. The facts with no pinned source
  (WDOG5, register offsets, clock roots, the instances the System Manager gives
  the M7) stay TO CONFIRM and are listed in `docs/plans/1440.md` slice 9.
