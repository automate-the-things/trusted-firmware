### Added

- **An STM32H5 Ethernet DMA reset is tested to keep DMAMR's other bits**
  (#599, `src/hal/cortex-m/stm32h5/hal_eth_mac.c`).
  `test_h5_eth_mac` now pins that `tfw_eth_mac_reset` sets SWR beside the
  mode bits already in DMAMR and times out at once on a budget of no spins.
  Test-only: no firmware changes.
