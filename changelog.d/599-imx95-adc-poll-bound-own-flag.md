### Added

- **The i.MX 95 ADC read's poll bound and its flag clearing are tested
  exactly** (#599). `test/unit/test_imx95_adc.c` ends a conversion on the
  100000th poll, which is read, and on the 100001st, which times out; and reads
  channel 1 with channels 0 and 1 flagged, leaving only channel 0's
  end-of-conversion flag set (`src/hal/cortex-m/imx95/hal_adc.c`). Test only;
  the driver is unchanged.
