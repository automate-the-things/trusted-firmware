### Fixed

- **The runner-label test opens a multi-line quoted scalar after an anchor or
  tag** (#615). `NOTE: &n "first` (or `!!str "first`) now starts the quoted
  scalar past its anchor or tag, so a quote inside its content no longer opens
  a new scalar that hides the rest of the workflow, and a misspelled
  `runs-on:` label in a later job is reported.
