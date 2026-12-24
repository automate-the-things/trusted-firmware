### Fixed

- **The ESP32-C3 and ESP32-P4 bootloader links declare each memory region
  once** (DS-11412). `layer0.ld` and `layer0_p4.ld`, read before IDF's
  `bootloader.ld`, no longer name `iram_seg` or `iram_loader_seg` as a region:
  their sections take an address behind the IDF section they follow, and an
  `ASSERT` keeps the region bound. ld no longer warns that a region is "not
  declared" and then redeclared. Section contents, alignment and the segment
  layout are unchanged.
