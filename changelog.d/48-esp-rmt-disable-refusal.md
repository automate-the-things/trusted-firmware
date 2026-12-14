### Fixed

- **The ESP32 RMT pulse capture checks rmt_disable** (#48). A refused disable
  returned the edges as TFW_OK, deleted nothing (the delete of an enabled
  channel is refused too) and left the receive interrupt writing into the
  caller's returned stack. It is now TFW_ERR_INTERNAL with nothing reported,
  the channel is kept off the stack and retried before the next capture,
  which is TFW_ERR_BUSY until the disable holds. A test now drives the
  receiver after the refused disable has returned and during the BUSY retry,
  and holds that the caller's output is untouched and the receive buffer and
  capture keep one static address.
