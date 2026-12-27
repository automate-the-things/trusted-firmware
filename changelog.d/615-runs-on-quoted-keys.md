### Fixed

- **The runner-label test reads quoted keys inside a `runs-on` mapping**
  (#615). `scripts/test_runner_labels.py` now reads quoted `group:` and
  `labels:` keys (`'labels':`, `"group":`) in a block or flow `runs-on`
  mapping, where it used to stop at the quoted key or miss the flow entry, so
  a misspelled label behind a quoted key passed.
- **The runner-label test decodes quoted keys before it names them** (#615).
  A double- or single-quoted `jobs`, `runs-on` or `labels` key is decoded as
  YAML decodes it (`"runs\x2don":`, `"\x6aobs":`, `"label\x73":`) before
  `scripts/test_runner_labels.py` compares its name, so an unknown label
  behind an escaped key spelling is reported, where it used to pass.
