### Fixed

- **The nightly gosec scan is clean again**. `tfwprov --write-pubkey` selects
  the slot constant instead of narrowing the flag's integer, and the ESP32
  wire check opens its reference file inside the file's own directory and
  refuses a layer name that its one-byte text head cannot hold.
