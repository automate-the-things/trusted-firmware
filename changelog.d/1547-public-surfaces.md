### Added

- **The public-surface inventory** (#1547): `docs/public-surfaces.md` lists
  every public surface with where it is defined, its version source and current
  value, the guard that covers it today, and the compatibility policy before
  and from the v1 release-candidate freeze. `make scripts-test` fails when a
  version the table names is missing from the code or holds another value.
- **Status-code and `tfwctl` output guards** (#1547): `sdk/go/status_mirror_test.go` fails when `include/tfw/status.h` and the SDK's Status constants disagree, and the `tfwctl` tests compare the usage text and every verb's text and JSON output with goldens in `sdk/go/cmd/tfwctl/testdata/` (`-update` rewrites them).
- **SUIT manifest and ATTEST response goldens** (#1547): `test_suit_golden` reads the policy-set and script envelopes in `test/data/suit/` with the current SUIT reader, and `sdk/go/attest_golden_test.go` replays ATTEST responses recorded from `tfwsim` in `sdk/go/testdata/attest/` through `Device.Attest` and verifies their signature; each golden is named with the release it was recorded at, and one changed byte fails its test.
- **Recorded device frames and DICE PSA token goldens** (#1547): `sdk/go/frames_golden_test.go` replays the frames `tfwsim` built at v0.4.2-alpha exchanged for each command in `sdk/go/testdata/frames/` and checks every request byte and decoded response, and `make xkms-test` checks the pinned go-xkms still accepts the golden DICE PSA token in `xkms/avr/testdata/dice-psa/`; `-update-frames` and `-update-dice-psa` record them.
- **Provisioning record version and goldens** (#1547): the `tfwprov` record has a layout version, its `version` member, absent in every record written so far and read as version 1 (version 1 is still written without it); `sdk/go/cmd/tfwprov/record_golden_test.go` reads and rewrites byte for byte the records in `sdk/go/cmd/tfwprov/testdata/records/`, and `-update-records` records this release's.
