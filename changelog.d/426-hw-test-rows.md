### Added

- **`make hw-test` knows the FRDM-MCXN947** (row `mcxn947`). The board's
  default image, the soft tier with GPIO, the scheduler, analog, PWM, tone,
  pulse, EEPROM and attest, has a row list in `cmd/tfwctl`, and its pin facts
  (LED, PWM, ADC, timer, pulse and tone pins) come from
  `boards/frdm-mcxn947/board.c` and `board_profile.h`. Before this,
  `make hw-test BOARD=frdm-mcxn947` refused the board. The run has not been
  made on a board yet.

### Changed

- **`xkms/avr` names tiers 4 and 5 by their sdk/go names**,
  `tfw.CryptoTrustZone` and `tfw.CryptoSoCEnclave`, now that the sdk/go it
  pins has them. The two constants it kept locally are gone. The mapping is
  unchanged.
