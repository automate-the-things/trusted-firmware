### Added

- **An i.MX 95 ADC read is tested to clear its stale channel flag before it
  starts** (#599, `src/hal/cortex-m/imx95/hal_adc.c`).
  `test_imx95_adc` now pins that `tfw_hal_adc_read` clears its channel's
  end-of-conversion flag before the start, so a conversion that times out
  leaves no stale flag and another channel's flag stays. Test-only: no
  firmware changes.
