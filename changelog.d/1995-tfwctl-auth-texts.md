### Changed

- **The tests of `tfwctl`'s authorization errors state the text themselves**
  (#1995). They took part of the expected text from the constant they checked,
  so a flag missing from the message passed. The errors of `ota-activate`,
  `ota-confirm` and the `--sig` and `--sig-file` flags are now compared with
  written-out text.
