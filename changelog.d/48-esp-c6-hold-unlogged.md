### Fixed

- **The ESP32-P4 says so when it cannot hold the C6 in reset** (#48). A
  refused gpio call in the board bring-up returned TFW_ERR_INTERNAL, which
  main() drops, and logged nothing, so a C6 left out of reset, radio and all,
  showed no trace on the console. The bring-up now logs one error line naming
  the enable GPIO.
