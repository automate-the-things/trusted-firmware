### Fixed

- **`app-header-check` compiles under the flag sets the builds use** (Refs #51). It used a flag set of its own, so a private header reachable through `APP_FW_CFLAGS`, `APP_HOST_BASE_CFLAGS` or `ESP_APP_CFLAGS` passed. It now reads each set from those variables, board by board, drops the machine flags so host gcc is enough, and probes for `src/core/app_runner.h` under each. The self-test plants a public header that includes a private header under `src/core/` and expects the failure under every set. `make app-header-sets BOARD=<b>` prints the sets.
