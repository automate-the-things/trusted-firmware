### Fixed

- **The in-image cache restore refuses a container path it cannot restore
  into** (#1480). `scripts/in-toolchain-image.sh` sends the `IN_IMAGE_CACHE`
  tree under the container directory's name into its parent, so a top-level
  directory (`/` or `/name`) or a path ending in `/` now exits 2 with one
  line naming `IN_IMAGE_CACHE`, before any container is created. The restore
  test also covers a hardlink, whose target is renamed with the members.
