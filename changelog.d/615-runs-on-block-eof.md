### Fixed

- **The runner-label test keeps a block scalar's line break only when the
  file has it** (#615). `scripts/test_runner_labels.py` added a final line
  break to every clip (`|`, `>`) or keep (`|+`, `>+`) block scalar, so a
  workflow ending in `runs-on: |` then `ubuntu-latest` with no final newline,
  whose YAML value is `ubuntu-latest`, failed as `'ubuntu-latest\n'`. A block
  scalar that reaches the end of the file now ends with a line break only
  when the file does.
