### Fixed

- **The AVR UART reports transmit-idle only when the last byte has left**
  (#1754): nothing cleared the transmit-complete flag, so after the first frame
  the line read as idle while the last byte was still in the shift register.
- **`PULSE_IN` and `PULSE_CAPTURE` on the AVR boards count the time that
  passed** (#1754): one pass of the polling loop was counted as 1 us, but the
  loop's own code was not, so widths and timeouts read short. A pass now has a
  fixed length, 1 us at 16 MHz and 2 us at 8 MHz, and is counted as that.
