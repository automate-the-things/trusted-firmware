### Changed

- **Three refusal tests prove what they name** (Refs #1754). A setting
  `scripts/in-toolchain-image.sh` refuses is shown to make no `docker` call at
  all, but for the `docker info` that comes before the memory bound is read.
  Each parameter `suit-install` does not hold is also tried as the override
  map's one entry, with its own value, and the comments say which position
  reaches which check. `scripts/verify-vectors.sh` is tried with a repeated
  name that stands apart from the first inside its family.
- **`src/hal/cortex-m/cm_cycles.h` declares the Cortex-M tick's two entry
  points** (Refs #1754), which `hal_tick.c` declared for itself.
