### Fixed

- **The runner-label test checks a job's flow mapping on the line after the
  job key** (#615). `scripts/test_runner_labels.py` read a job written as a
  flow mapping only when it sat on the job key's line, so `build:` then
  `{runs-on: qwne, steps: [...]}` on the next line passed with an unknown
  label. A flow mapping on the next deeper line after an empty job key, or
  after an empty `jobs:` key, is now that key's value, and a `runs-on` in it
  fails closed as `<runs-on in a flow mapping>`.
