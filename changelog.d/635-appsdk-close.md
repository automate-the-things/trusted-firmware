### Changed

- **The `application-sdk` row is shipped** (#635). Every requirement in
  `docs/application-sdk/engineering.md` (Row status) is done and pinned by a
  named test. The row's last items are each met by a test or a docs fix.
  `scripts/app_symbols.py` finds a linked symbol, exits 1 for one gc dropped,
  matches an `.lto_priv` suffix, and exits 2 on a non-ELF or missing file.
  `TFW_APP_STATIC_CHECK` fails to compile a capability or slot count the
  image lacks. `tfw_app_config_write` returns the EEPROM's refusal. The Go
  SDK's `AppInfo` ignores an appended tail. The Row status table's
  `file:line` citations now match the code.
