### Fixed

- **The wire page gives the heartbeat period the firmware uses** (#1754): the
  `HSM_HEARTBEAT` row said one second. The period is the held policy set's own,
  and with no set held there is none. The row also names the five `HSM_*`
  commands that apply the time first; `HSM_RECORD_READ` does not.
- **The head comment of `sdk/go/go.mod` names who imports the module** (#1754):
  it said nothing did. go-trusted-platform and the `xkms` adapter module do.

### Added

- **The testing page says what simavr does not show about the boot lock bits**
  (#1754): it does not enforce them, so that the application cannot read the
  soft root's UDS rests on the part.
