### Changed

- **Link tests that hold their own expectation** (#55).
  `scripts/test_board_rows.py` names the controller each AVR Ethernet row links
  instead of asking the build for it, checks every AVR row without Ethernet,
  and compares vendored sources with a list. `TestE2ELinksOTAControlState` runs
  `ota-activate` and `ota-confirm` over serial and TCP on an image with no
  operator session, where both answer `TFW_ERR_BAD_STATE`.
