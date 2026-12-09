### Added

- **The i.MX95 LPI2C register packing is tested field by field** (#599).
  `test/unit/test_imx95_lpi2c_clock.c` packs MCCR0 from four distinct counts
  (LO, HI, SETHOLD, DATAVD in that order, each cut to six bits) and builds
  MTDR command words (the command over one data byte, data past a byte cut)
  (`src/hal/cortex-m/imx95/lpi2c.h`). Test only; the driver is unchanged.
