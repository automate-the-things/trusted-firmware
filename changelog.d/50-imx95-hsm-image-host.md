### Added

- **The i.MX 95's HSM image runs on the host register model** (Refs #50).
  `test_imx95_hsm_image` and `test_imx95_hsm_image_ids` link the real
  decision engine, command table, loop, record, RAM store, SUIT reader and
  soft P-256 verifier with the i.MX 95's HSM port, intake, enclave and
  System Manager drivers over `test/model/imx95_model.c`. With the board's
  zero ids and key the image refuses the test vectors' policy set, idles on
  silence and locks down on a report without a frame to either channel.
  With stand-in ids and the test vectors' key, silence sends the lockdown
  frames in order, a reported S4 sends no key delete, and an observed S1
  with a verdict records A4 unsupported and locks down. The board's ids
  and tenant key in `board_profile.h` are now `#ifndef`, so a host build can
  set them by `-D`.
