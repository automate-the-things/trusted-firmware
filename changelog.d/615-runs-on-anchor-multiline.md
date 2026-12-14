### Fixed

- **The runner-label test fails closed on an alias to a multi-line plain
  scalar** (#615). An anchored plain scalar that goes on to deeper lines
  (`RUNNER: &r codex` then `    qwne`, which YAML reads as `codex qwne`) is no
  longer stored as its first line: `runs-on: *r` is reported as
  `<unresolved alias *r>`. A one-line anchored scalar resolves as before.
