### Changed

- **The application SDK's two APP_CMD requirement rows are done** (Refs #635): `docs/application-sdk/engineering.md` cites the dispatcher, the stand-in, `APP_COMMANDS` and the Ethernet allow-list by `file:line` and names the test functions that prove them; the counts are recomputed, and the follow-ups slice records APP_CMD as landed after owner ruling 1243.

- **Board-independent is done** (Refs #635): the esp32-qemu-test boot of the example application is observed on main, so the row cites that run and the counts are 18 done, 2 partial.
- **Builds against a released SDK version is done** (Refs #635): `v0.5.1-alpha` is the first release carrying APP_CMD, and `make app-sdk-check` passes on its commit; the counts are 19 done, 1 partial.
