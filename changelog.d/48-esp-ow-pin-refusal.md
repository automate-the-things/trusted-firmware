### Fixed

- The ESP32 1-Wire reset, write and read refuse a pin the gpio driver refuses with BAD_PIN and leave its tone and PWM alone, as the SPI CS does, instead of reporting no device or bytes read from a pad never taken (Refs #48).
