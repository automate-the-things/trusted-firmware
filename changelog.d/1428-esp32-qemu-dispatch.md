### Changed

- **CI: `esp32-qemu-test` runs on a PR branch by dispatch** (#1428).
  `gh workflow run ci.yml --ref <branch> -f esp32_qemu=true` runs that job alone
  at any ref; every other job skips, the full tier stays off, and CI Gate passes
  iff `esp32-qemu-test` succeeded. A dispatch without the input is unchanged.
