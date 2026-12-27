### Added

- **The i.MX 95 SAR ADC read is tested on its data mask and its conversion
  wait** (#599). `test/unit/test_imx95_adc.c` sets PCDR bits 12-15 beside a
  sample: the read returns only the 12 CDATA bits; and a conversion that ends
  90000 polls in is read, not timed out (`src/hal/cortex-m/imx95/hal_adc.c`).
  Test only; the driver is unchanged.
