### Fixed

- **The link test reads no caller environment** (#55).
  `scripts/test_board_rows.py` clears the build switches a caller exports
  (`ETH_CHIP` and `SOFT_ID` among them), and compares sources under
  `test/third_party/` too. The Ethernet transport's size table states the
  ATmega328P's flash, RAM and stack figures as `make size-check` prints them.
