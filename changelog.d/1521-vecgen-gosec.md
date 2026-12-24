### Fixed

- **`vecgen` reads and writes only under the repository root it is given**
  (#1521). `make vectors` passes `-root ..` with `-header` and `-mirror` named
  under it; an absolute name, a `..` out of the root or a symlink out of it is
  refused. A file it creates is written 0600 (the header and the Go mirror it
  rewrites keep their mode), and a DER length past 0xFFFF is an error, not a
  truncated length. The nightly gosec findings G115, G304, G306 and G703 in
  `xkms/avr/internal/vecgen` are fixed in the code, with no suppression.
