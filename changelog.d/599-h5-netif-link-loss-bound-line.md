### Fixed

- **The STM32H5 netif no longer says "eth: dhcp bound" again when a bound link goes down** (#599).
  The bound line now also needs the link to be running after the link watch,
  so the poll that loses the link says nothing and a later rebind says the
  line once (`src/hal/cortex-m/stm32h5/hal_eth_netif.c`); `test_h5_netif` pins it.
