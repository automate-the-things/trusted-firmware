### Fixed

- **`tfwsim --boot-floor` without `--boot-key` is an error** (#1754): it was ignored in silence; tfwsim now says so and ends with exit status 2, as `--app-image` without the key does.
- **`tfwsim-prov` hands the boot block over again after a reset** (#1754): the evidence after a RESET carries the FWHash `--image-hash` names; it carried zeros.
