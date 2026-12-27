### Fixed

- **The runner-label test tracks a scalar that starts on the line after an
  empty value** (#615).
  `scripts/test_runner_labels.py` used to miss a quoted or block scalar whose
  value starts on the line after its key or `-` (`NOTE:` then `"first`), read
  a `text: 'foo` line inside it as a key opening a quote, and skip every later
  line, so a misspelled `runs-on` label in a later job passed. It now looks
  past blank and comment lines to a deeper line that opens a quoted scalar, a
  flow or a block scalar header, and tracks that scalar from there.
