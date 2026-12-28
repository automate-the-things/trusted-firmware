### Added

- **The exported API of `xkms` and `xkms/avr` is held to a record** (#1441):
  `TestAPISurface` in `make xkms-test` fails when an exported name is added,
  removed or changed, and `make api-doc-check` fails when one has no row in
  `docs/xkms-adapter/api.md`. Until the version 1 freeze the surface may change
  with no migration code; the record is updated in the same commit.
