### Changed

- **The STM32H573I-DK's image under TF-M runs at the clock TF-M leaves**
  (#1891). A `TFM_NS=1` image is built for 240 MHz and no longer sets the
  clock: it writes the flash's programming delay, `WRHIGHFREQ`, and no other
  clock, power or wait-state field. The baud rate, SysTick, the timers, the
  MDIO clock and the ADC prescaler follow the clock. `I2C=1` does not build
  with `TFM_NS=1`: its bus timing is for 64 MHz. Every image without TF-M
  makes the register writes it made before.

### Added

- **`scripts/tfm-ns-needs.py` answers `hclk=<Hz>`** (#1891). It works out the
  clock from the PLL1 values and the prescalers BL2's source writes, and
  refuses another clock than the one asked for, or a source in a form it does
  not know.
