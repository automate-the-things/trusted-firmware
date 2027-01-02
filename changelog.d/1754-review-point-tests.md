### Fixed

- **`make lint-no-vtable` refuses a HAL function's name in parentheses after a cast or a return** (#1754). `fn_t f = (fn_t)(tfw_hal_gpio_read);` and `return (tfw_hal_gpio_read);` passed, as the parentheses were taken for a call's.
- **The device layers tests read the reference CoSWID's payload** (#1754). They took the first bytes that looked like the `fw` file-entry, wherever they stood, and now refuse a tag that carries evidence.
