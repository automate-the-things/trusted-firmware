### Added

- **The STM32H5 TCP wire's tcp_output calls are tested** (#599).
  `test/unit/test_h5_wire_connect.c` now counts its tcp_output stand-in, and
  pins that a send pushes its queued bytes after the write and that a send
  refused for no room or by tcp_write still pushes the queue
  (`src/hal/cortex-m/stm32h5/hal_eth_wire_tcp.c`). Test only; the driver is
  unchanged.
