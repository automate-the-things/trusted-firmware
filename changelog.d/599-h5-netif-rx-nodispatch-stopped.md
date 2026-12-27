### Added

- **The STM32H5 signature-time rx drain's stopped-MAC guard is tested** (#599).
  `test/unit/test_h5_netif.c` now pins that `tfw_h5_eth_service_rx_nodispatch`
  in `src/hal/cortex-m/stm32h5/hal_eth_netif.c`, which `tfw_sign_yield` calls
  during every software signature, reads nothing from the MAC while bring-up
  has not started it. Test only; the driver is unchanged.
