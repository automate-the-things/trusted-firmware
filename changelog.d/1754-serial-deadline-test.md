### Fixed

- **The SDK's reset-command tests no longer race their own deadline** (#1754).
  On a loaded machine, starting the reset command alone could outlast the
  bound the tests gave it, and they failed on the wrong error. The bound now
  leaves room for a process start, and the redials run on a fake clock.
