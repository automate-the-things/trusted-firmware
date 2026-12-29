### Fixed

- **`make clean` keeps the EEPROM copy and the factory record of an AVR part**
  (#1754). `make boot-flash` saved both straight into `build/`, which
  `make clean` empties, so the only copy of a part's EEPROM and factory state
  could be deleted. `BOOT_FIRST_FLASH=1` now writes
  `build/records/factory-<board>-<UTC>.mk` and its two raw reads, and
  `BOOT_EEPROM_RESTORE=1` saves `build/records/eeprom-<board>-<UTC>.hex`;
  `make clean` keeps `build/records/`. Files an earlier `boot-flash` left in
  `build/` are not moved: move them to `build/records/` before `make clean`.
  `scripts/test_clean_keeps_records.py` runs each flash against a stand-in
  `avrdude`, then `make clean`.
