### Added

- **The layout of the RP2350's signed image definition** (#1893).
  `tfw_rp_image_def_signed` in `src/hal/cortex-m/rp2350/soc_calc.h` lays out
  the block the boot ROM reads when its secure boot is on, from the image's
  addresses, a hash, a public key and a signature. The load map covers the
  image on both sides of the block, and the hash covers the block up to the
  signature. No image carries the block yet: the build still links the
  unsigned one, and nothing signs.
