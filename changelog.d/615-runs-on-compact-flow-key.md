### Fixed

- **The runner-label test reads a compact quoted flow key as YAML does**
  (#615). A quoted key's colon needs no blank after it (`{"NOTE":"text"}`),
  so the quote that follows opens the value, and a quote inside that value
  no longer hides later jobs' runner labels.
