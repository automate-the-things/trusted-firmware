### Changed

- **`tfwctl reset --json` names the mode it sent**: `"mode"` is `"soft"` or
  `"boot"`. It was the argument list, `[]` or `["boot"]`, so a reader of the old
  array must read a string (#1754).

### Fixed

- **A Go SDK command on a context already cancelled sends nothing** (#1754).
  `Device.Do`, and every method built on it, returns the context's error before
  it writes the frame. It used to send the command and then return the error, so
  a pin, a reset or a write could still take effect.
- **`tfwprov --record` syncs the record** (#1754). The file is synced before it
  replaces the old one, and its directory after, so a record reported as written
  survives a power loss. The file mode is 0600, as before.
