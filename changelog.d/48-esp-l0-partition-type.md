### Fixed

- **The ESP32 layer 0 finds tfw_plat as a data partition** (#48). Its
  partition-table walk matched the label alone, so an app partition named
  tfw_plat ahead of the data one was read as the platform block, and a
  platform write erased and rewrote that partition's first sector. It now
  matches only a data entry, as the application's lookup does.
