### Added

- **The FRDM-IMX95 M7's live PWM pins are tested through CAPS' PWM state and
  the pin page** (#599). `test/unit/test_board_frdm-imx95-m7.c`, in the PWM=1
  row with the TPM known and the pad handoff, checks that only pins 2 and 3
  report a PWM channel and that their pages carry GPIO2's port, their bit and
  the channel (`boards/frdm-imx95-m7/board.c`, `src/core/board_lookup.c`).
  Test only; the board table is unchanged.
