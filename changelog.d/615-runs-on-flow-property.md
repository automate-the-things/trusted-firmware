### Fixed

- **The runner-label test opens a quoted scalar after an anchor or tag inside
  a flow** (#615). A node property at a flow value's start
  (`env: {NOTE: &n "first` ... `last"}`) no longer hides the quote after it,
  so a multi-line quoted value does not swallow the later jobs and their
  misspelled `runs-on:` labels are reported.
