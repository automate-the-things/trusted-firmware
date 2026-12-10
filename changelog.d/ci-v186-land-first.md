### Changed

- **`scripts/in-toolchain-image.sh` v8 seeds a nearly empty cache volume**
  (ci-template v1.85.3 (3)). A `pr` or `mq` Go cache volume is now seeded from
  `main`'s when it is under 512 MiB and under a quarter of `main`'s, not only
  when it is empty, so a class that wrote a little before `main`'s cache
  existed no longer stays cold.
