### Added

- **The STM32H5 TCP initial sequence number is tested against a known
  answer** (#599). `test/unit/test_h5_netif.c` checks
  `tfw_h5_tcp_isn_keyed` against a SHA-256 value computed outside the
  firmware, so the byte layout of addresses, ports and key is pinned
  (`src/hal/cortex-m/stm32h5/hal_eth_netif.c`). Test only; the driver is
  unchanged.
