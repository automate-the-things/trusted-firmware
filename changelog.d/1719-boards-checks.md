### Added

- **Board checks** (#1719, row `boards`, `docs/boards/engineering.md`).
  `scripts/board-check.py` fails for a board with a boot section whose
  `profile.mk` states no `BOARD_TIERS`. The ATmega32U4 states its own,
  `soft atecc608a`, the list it took by default before.
