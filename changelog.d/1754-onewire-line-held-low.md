### Fixed

- **A 1-Wire line held low no longer reads as a device** (#1754). A bus shorted
  to ground, or with no pull-up, is low all the time, and `ONEWIRE_RESET` took
  that low for a presence pulse. The AVR, MPS2 and ESP32 ports now let the line
  go and read it before the reset pulse: a line that is low then answers
  `presence` 0 with `TFW_OK`, and no pulse is sent.
