### Added

- **`make bench-flash BOARD=rp2350-pico2w`** (#1893): writes the signed set
  `make cortex-m-dk-image` packs for the Pico 2 W, which the goal refused
  until now. tfw-boot, the application and the platform block are each written
  with `picotool load -v` and read back on their own, and the user EEPROM is
  left as it was. Without a whole factory record of the board it writes
  nothing and names the `make board-record` command to run. It has not run on
  a board.
