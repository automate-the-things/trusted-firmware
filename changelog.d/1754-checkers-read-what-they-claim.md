### Fixed

- **`make lint-no-vtable`** (row `device-capabilities`, #1754) refuses a HAL
  function's name in parentheses that only group it, `f = (tfw_hal_gpio_read);`,
  and one in the body of a `#define`. A call in either place stays legal.
- **`scripts/board-check.py`** (#1754) reads a `//` comment that ends in a
  backslash through its next line, and joins a makefile's lines only after an
  odd number of backslashes when it reads `BOARD_TIERS`.
- **`tfwprov --record` leaves out the directory sync on Windows** (#1754), where
  it is expected to be refused and would report a written record as an error.
  The Windows build is checked with `go vet`; it has not run on Windows.
