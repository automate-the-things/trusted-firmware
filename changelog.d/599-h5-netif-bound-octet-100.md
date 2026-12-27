### Added

- **The STM32H5 dhcp bound line is tested on an octet of 100** (#599,
  `src/hal/cortex-m/stm32h5/hal_eth_netif.c`).
  `test_h5_netif` now pins that the "eth: dhcp bound" console line prints
  192.0.2.100 with its hundreds digit. Test-only: no firmware changes.
