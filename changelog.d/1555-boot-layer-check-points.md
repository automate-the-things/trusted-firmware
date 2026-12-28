### Fixed

- **`board-check` no longer takes a comment or a longer name for a boot
  evidence layer** (#1555). A declaration on the continued line of a
  `profile.mk` comment, and a name such as `PLAYER_BOOT`, were refused as a
  board that names a "boot" layer. Every real declaration is still refused.
