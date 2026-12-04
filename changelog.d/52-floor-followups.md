### Fixed

- **The ESP32 layer 0 floor keeps its floor through a retention fault and a
  failed read-back** (#1406). The first raise writes both `tfw_floor` copies
  (A, read back, then B), so a copy that goes bad after the only raise leaves
  the floor in the other instead of reading floor 0. A read-back that fails is
  read again; failing twice, layer 0 logs it, keeps the trial and resets, so a
  floor that did rise is never paired with a fallback to the slot it refuses.
  The ESP32-P4 bootloader places layer 0's code after IDF's in
  `iram_loader_seg`, as the C3 does.
