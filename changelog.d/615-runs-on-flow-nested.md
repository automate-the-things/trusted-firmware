### Fixed

- **The runner-label test reads only a job's own `runs-on` in a flow
  mapping** (#615). `scripts/test_runner_labels.py` failed a job written as
  a flow mapping on a `runs-on` key at any depth, so
  `call: {uses: ./.github/workflows/reuse.yml, with: {runs-on: x}}`, a
  reusable workflow input, failed as `<runs-on in a flow mapping>`. Only a
  direct key of the job's flow mapping is now a runner field; a `runs-on`
  under `with:`, `env:` or any other nested mapping is not.
