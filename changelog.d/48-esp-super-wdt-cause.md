### Fixed

- **The ESP32-P4 and ESP32-C3 layer 0 reads a super-watchdog reset as a
  watchdog** (#48). `RESET_REASON_SYS_SUPER_WDT`, which ESP-IDF itself reports
  as a watchdog reset, read as an unknown reset cause, and the application
  passed that on to the host.
