### Fixed

- **The runner-label test checks the jobs of a workflow whose root mapping is
  indented** (#615). The `jobs:` key is found at the indent of the document's
  first key line (after any `%` directive or `---`), not only at column 0, so
  a misspelled `runs-on:` label under `  jobs:` is reported.
