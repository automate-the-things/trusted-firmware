### Added

- **Board checks** (#1719, row `boards`, `docs/boards/engineering.md`).
  `scripts/board-check.py` fails for a board with a boot section whose
  `profile.mk` states no `BOARD_TIERS`. The ATmega32U4 states its own,
  `soft atecc608a`, the list it took by default before. It also fails when the
  code of `src/core`, `src/caps` or `src/proto` names a board; comments are not
  read. And it fails for a board that lists `optiga` in `BOARD_TIERS`: OPTIGA is
  a measured row until row `optiga-trust-m` names a board.
- **`make cortex-m-dk-image BOARD=rp2350-pico2w`** (#1719): the Pico 2 W's
  signed bench set, tfw-boot, the application and a platform block, as for the
  STM32H573I-DK and the FRDM-MCXN947. The goal now ends in `make cm-dk-verify`,
  which holds every byte of the packed set to the build and the signature and
  refuses a changed one. `make bench-flash` still refuses this board, and the
  set has not run on it.
