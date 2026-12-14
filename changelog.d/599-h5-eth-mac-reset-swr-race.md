### Fixed

- **The STM32H5 MAC reset success test no longer races its timer** (#599).
  The timer handler in `test/unit/test_h5_eth_mac.c` records DMAMR and clears
  SWR only once the reset has set SWR, so a scheduling delay before the reset
  can no longer fail it. Test only; the driver is unchanged.
