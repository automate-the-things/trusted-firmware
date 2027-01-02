### Changed

- **On the STM32H5, `tfw-boot` raises the part's hide level to 2 before the
  application starts** (#1902). It leaves through `JumpHDPLvl2`, ST's service in
  system flash, and starts no application when the level does not rise: it goes
  to recovery. An MPU region over the application's flash, read-only and
  executable, stays on while the application runs. No option byte is written.
  With the factory's option bytes no flash is hidden, so the level alone keeps
  nothing from the application. No part has run it yet.
