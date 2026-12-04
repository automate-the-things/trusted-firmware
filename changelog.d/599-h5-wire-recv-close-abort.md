### Changed

- **The STM32H5 TCP wire's receive callback leaves a deferred close to
  lwIP, and says so** (#599). On an error or a FIN on an old pcb, the
  callback in `src/hal/cortex-m/stm32h5/hal_eth_wire_tcp.c` drops
  `tcp_close`'s result. The linked lwIP turns a FIN it has no memory for
  into `ERR_OK` with `TF_CLOSEPEND` set and sends the FIN from
  `tcp_fasttmr`, so the pcb is never left without an owner and there is no
  error to act on. The callback now explains this in a comment, and its
  behaviour is unchanged: one close, no reset, `ERR_OK` to lwIP. Tested in
  `test/unit/test_h5_wire_connect.c`.
