### Fixed

- **The STM32H573I-DK's TF-M boot stage programs no option byte** (#608
  slice 4, Refs #608): `scripts/tfm-build.sh` builds BL2 without the switches
  that write option bytes, and refuses a build that kept one. It is a
  development build: it runs without WRP and HDP. `make tfm-flash` now also
  refuses a board record whose secure boot address is not that of the set's
  BL2, and asks for a new record when TZEN or the address is not shown. The
  board page says which option bytes the bench run sets, to what value, and
  that they are set back from the record.
