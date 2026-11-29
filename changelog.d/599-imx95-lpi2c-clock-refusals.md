### Added

- **The i.MX 95 LPI2C clock arithmetic is tested on the rates it refuses**
  (#599). `test/unit/test_imx95_lpi2c_clock.c` asks for a zero bus rate and
  for quotients of 3, 2, 1 and 0 (a bus above the clock): each is refused with
  TFW_ERR_RANGE and neither register value is written
  (`src/hal/cortex-m/imx95/lpi2c.h`). Test only; the driver is unchanged.
