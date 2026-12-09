### Fixed

- The ESP32 wire checks that each socket went non-blocking: a listener fcntl refuses is closed and tfw_hal_uart_init returns TFW_ERR_INTERNAL with a warning, so accept() can no longer block the superloop, and a host whose socket fcntl refuses is closed at the door with a warning, never replacing the current host or taking the boot hold (Refs #48).
