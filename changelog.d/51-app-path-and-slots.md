### Fixed

- **An application can no longer include a HAL-private header** (#51). Its
  include path held the whole HAL directory, on a part, on an ESP32 and on the
  host; it now holds a directory with `hal_types.h` alone
  (`src/hal/<arch>/app/`, `test/mock/app/`). An application that includes
  `tfw/*.h` only builds as before. `make app-header-check` probes every HAL
  header by its bare name under each flag set, and its selftest sees a planted
  one refused.
- **A build with two update slots says so** (#51). `TFW_OTA_SLOTS` is 2 with
  `BOOT_AB=1`: the ATmega2560, and an MPS2 board built with it. It was 1, so
  an application that declares `TFW_APP_OTA_AB` did not compile with
  `TFW_APP_STATIC_CHECK`, and was refused at boot without it. `test_sys_store`
  and `scripts/test_app_static_check.py` take the count from the board's own
  build flags.
