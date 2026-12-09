### Fixed

- **The CI reaper bounds its docker calls** (#640, ci-template v1.83.1). `scripts/reap-stale-ci-stacks.sh` v6 runs every docker call under `REAP_CMD_TIMEOUT` seconds (default 30) and starts nothing new, and stops waiting for the image lock, once `REAP_BUDGET` seconds (default 300) have passed. A container it cannot inspect in time is kept, and it always exits 0, so a slow runner host no longer holds CI Gate to its 15-minute timeout.
