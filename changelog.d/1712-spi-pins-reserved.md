### Fixed

- **SPI holds MOSI, SCK and SS from its first use until reset** (#1712). A
  `DIGITAL_WRITE`, a timed hold, PWM, a tone or a 1-Wire command could drive a
  pin SPI was using. On the ATmega328P, ATmega2560 and ATmega32U4 those commands
  now answer `TFW_ERR_RESERVED_PIN` on the three pins once SPI is on. SPI is off
  after boot, so the pins are ordinary ones until the first `SPI_CONFIG` or
  `SPI_XFER`. That command answers `TFW_ERR_BUSY` while a hold, PWM or a tone is
  on one of them, and MOSI or SCK as its chip-select answers
  `TFW_ERR_PROTECTED_REGION`.
