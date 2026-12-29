### Added

- **The board announces a tamper response before it acts** (row
  `hsm-self-defence`, #50). `src/core/hsm_notice.c` writes the 28-byte
  tamper-event record of trusted-imx95's contract, and the engine hands it to
  one new port function, `tfw_hsm_port_notice`: `TAMPER_ASSERTED` before the
  first action of a response that does more than record, `SHUTDOWN_IMMINENT`
  before the first of power-off, keys-lock and shutdown. While lockdown is
  latched each HSM_HEARTBEAT sends the latest code again under the next
  sequence number. A notice that cannot be sent changes no action. tfwsim,
  QEMU and the i.MX 95 answer `TFW_ERR_UNSUPPORTED`: none has a channel to the
  A55 yet. The CRC-32 of the i.MX 95's SCMI channel moves to
  `src/core/crc32.c`, one copy for both. No wire change.
