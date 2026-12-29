### Changed

- **I2C is off after boot, and keeps SDA and SCL from its first command until
  reset** (#1806). A host could drive a pin the bus was using. On the
  ATmega328P, ATmega2560 and ATmega32U4 the first `I2C_CONFIG` or `I2C_XFER` the
  device accepts now takes the two pins, and until then they are ordinary pins.
  Two answers change for a host:
  - `PIN_MODE`, `DIGITAL_WRITE`, `TIMER_SET`, `PWM_WRITE` or a 1-Wire command on
    SDA or SCL after an I2C command is `TFW_ERR_RESERVED_PIN`, and either pin as
    `SPI_XFER`'s chip-select is `TFW_ERR_PROTECTED_REGION`. `DIGITAL_READ` still
    works.
  - The first I2C command is `TFW_ERR_BUSY` while a timed hold or PWM is on SDA
    or SCL. It takes neither pin.
