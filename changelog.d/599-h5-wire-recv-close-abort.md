### Fixed

- **The STM32H5 TCP wire resets a connection it could not close** (#599).
  The receive callback in `src/hal/cortex-m/stm32h5/hal_eth_wire_tcp.c`
  ignored `tcp_close`'s error, so a close that found no memory for the FIN
  left the pcb open with its callbacks already unhooked and nothing to close
  it again, holding one of lwIP's two TCP pcbs; it now aborts the pcb and
  returns `ERR_ABRT`, as `tfw_h5_wire_finish` already does. A close that
  succeeds is unchanged. Tested in `test/unit/test_h5_wire_connect.c`.
