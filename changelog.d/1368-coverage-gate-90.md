### Changed

- **The sdk/go race coverage gate is the template's 90** (DS-11233, #1368) in `.github/workflows/ci.yml`: `COVERAGE_THRESHOLD` 59 -> 90. It is the floor of the Unit and race [race] leg's sdk/go `-race` step, which measured 98.0% on main.
