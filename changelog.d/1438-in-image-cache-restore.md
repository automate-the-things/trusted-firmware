### Fixed

- **The in-image cache restore works on a cache hit** (#1438).
  `scripts/in-toolchain-image.sh` sent the `IN_IMAGE_CACHE` tree to
  `docker cp -` with the container path itself as the destination, which the
  unstarted container does not have, so the TF-M secure build failed on every
  pull request after its first run saved the cache. The tree now goes into
  the parent directory under its own name.
