### Changed

- **The ATmega32U4's OTA images are measured** (#52, row `ota`).
  `docs/ota/engineering.md` records, at `383ec3b5` with avr-gcc 14.2.0, the
  `ETH=1` stager at 18 490 / 14 336 bytes (4 154 over; 14 982 without the
  stager) and the `PREV` restore row
  `atmega32u4:atecc608a:atecc608a:atecc608a:0:1` at 1 730 bytes over its
  4 096-byte boot section, with the boot image's ten largest symbols. Neither
  fits with the tree's size flags and no check is cut to make it fit, so the
  32U4's restore row stays out of `BOOT_SUPPORTED` and goes back to the owner.
