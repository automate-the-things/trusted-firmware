### Added

- **The STM32H5 netif's new-MAC DHCP path is tested** (#599).
  `test/unit/test_h5_netif.c` now binds a lease, writes a block with a new MAC
  and pins that the old lease is released under the old MAC, the address
  dropped, and DHCP started over from DISCOVER with the new MAC at the next
  link up (`src/hal/cortex-m/stm32h5/hal_eth_netif.c`). Test only; the driver
  is unchanged.
