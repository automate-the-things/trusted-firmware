### Fixed

- **The element simulators relink when `TFWSIM_ALIAS_TMPL` changes** (#1447).
  A default build after a `TFWSIM_ALIAS_TMPL=v2` build left
  `tfwsim-atecc608a` and `tfwsim-manifest` on the version-2 template, so
  `make xkms-test` and `make sdk-test` failed. Both now depend on a stamp under
  the host build directory that holds the value and changes only with it.
