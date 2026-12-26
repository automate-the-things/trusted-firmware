### Added

- **Board checks** (#1719, row `boards`, `docs/boards/engineering.md`).
  `scripts/board-check.py` fails for a board with a boot section whose
  `profile.mk` states no `BOARD_TIERS`. The ATmega32U4 states its own,
  `soft atecc608a`, the list it took by default before. It also fails when the
  code of `src/core`, `src/caps` or `src/proto` names a board; comments are not
  read. And it fails for a board that lists `optiga` in `BOARD_TIERS`: OPTIGA is
  a measured row until row `optiga-trust-m` names a board.
