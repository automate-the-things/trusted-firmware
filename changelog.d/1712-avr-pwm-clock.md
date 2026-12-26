### Fixed

- **`PWM_WRITE` on the AVR boards starts its timer's clock** (#1712): the
  command answered OK, but nothing had set the timer's clock select, so the pin
  never carried the duty. The rate is F_CPU / (64 x 510), about 490 Hz at
  16 MHz.
- **PWM and tone no longer take Timer2 from each other** (#1712): on the
  ATmega328P and ATmega2560 the later of `TONE` and `PWM_WRITE` reprogrammed the
  timer under the first. It is now answered `TFW_ERR_BUSY`, and the first keeps
  running until `PWM_WRITE` with a duty of 0 on its pin, or `NO_TONE`.
