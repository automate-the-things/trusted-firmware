### Changed

- **The two AVR UART drivers share one ring** (Refs #1754). The size checks, the
  four buffers and indices, and the receive step of the hardware and the
  software UART are `src/hal/avr/uart_ring.h`'s; each driver keeps how it starts
  its transmitter and when that is idle. Behaviour and image sizes are
  unchanged.
- **Four refusals of `make` state their reason in words** (Refs #1754): a crypto
  tier a board does not support, `MEASURE_SOFT_CSR=1` on another board,
  `OTA_MANIFEST=1` on the ATmega328P and ATmega32U4, and `image-seal` without
  the SUIT envelope.
