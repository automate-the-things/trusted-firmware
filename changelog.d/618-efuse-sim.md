### Added

- **A host eFuse simulation tier** (#618, owner ruling 1881).
  `test/mock/esp32/efuse_sim.c` keeps the fuse rules on the host, behind
  ESP-IDF's eFuse calls: a bit burns once and only ORs in, burning a bit
  already 1 is refused, the secure version is unary, a burn past a field's
  width or behind its write-disable bit is refused, and a refused burn
  changes nothing (`test_efuse_sim`). The production code runs over it
  unchanged: `src/hal/esp32/prov_uds.c` burns the UDS once, read- and
  write-protected, and refuses a second burn with the first UDS kept
  (`test_efuse_sim_uds`); layer 0's fuse floor, built with
  `TFW_L0_FUSE_FLOOR=1`, follows the simulated secure version, advances
  with it and never goes back (`test_boot_hal_esp32_fuse`). Nothing touches
  a device.
