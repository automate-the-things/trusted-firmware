### Added

- **The STM32H5 TCP wire's keepalive timing is tested** (#599).
  `test/unit/test_h5_wire_connect.c` now pins that the first and a redialled
  connection are probed after 15 s of silence, then 3 times 5 s apart
  (`src/hal/cortex-m/stm32h5/hal_eth_wire_tcp.c`). Test only; the driver is
  unchanged.
