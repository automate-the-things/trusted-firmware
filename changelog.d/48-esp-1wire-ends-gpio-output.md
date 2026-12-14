### Fixed

- A 1-Wire reset, write or read that takes an ESP32 pin MODE made an output ends the capture's loop back there, so a later capture on the open-drain bus is input-only and never drives it (Refs #48).
