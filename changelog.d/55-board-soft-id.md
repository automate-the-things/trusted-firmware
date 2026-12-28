### Fixed

- **The link test ignores what a board's profile leaves unset** (#55).
  `scripts/test_board_rows.py` also clears `BOARD_SOFT_ID` and the other board
  and architecture variables that change a row's sources when a caller exports
  them. The Ethernet transport's pages give the flash, RAM and stack figures of
  the ATmega328P and ATmega2560 images as `make size-check` prints them.
