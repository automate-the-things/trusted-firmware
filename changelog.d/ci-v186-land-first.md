### Changed

- **`scripts/in-toolchain-image.sh` v8 seeds a nearly empty cache volume**
  (ci-template v1.85.3 (3)). A `pr` or `mq` Go cache volume is now seeded from
  `main`'s when it is under 512 MiB and under a quarter of `main`'s, not only
  when it is empty, so a class that wrote a little before `main`'s cache
  existed no longer stays cold.
- **`go mod verify` runs nightly only.** It reads the network, so sdk/go's
  moves from `sdk-verify` (which every pull request runs) to `go-mod-verify`,
  which now covers every module in `GO_MODULES` and which `scans.yml` runs
  nightly; a pull request already skipped `go-mod-verify` and `xkms-security`.
  Nothing it verifies is dropped. `scripts/test_go_mod_verify_mk.py` proves it
  from make's rule database.
- **`make scripts-test` runs the ci-template v1.86 suite.**
  `scripts/test_ci_v186.py` runs `scripts/testdata/ci-v186-tests.py`; until the
  v1.86 port lands it prints one line naming the missing suite, and it fails
  once `.github/ci-template-data.json` says v1.86 and the suite is still
  missing. The toolchain image installs `python3-yaml`, which the suite needs.
