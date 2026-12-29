### Changed

- **`make xkms-vet`** (#1754) runs `go vet` on `xkms/` with the tags of its
  simulator tests and of the recorder of its pinned device frames, and
  `make xkms-test` runs it first. The recorder is
  `xkms/avr/internal/record`, built only with the `record` tag; under
  `testdata/` nothing compiled it.
- **`HW_TFM_BOARDS` in `mk/go.mk` is the one list of boards `TestTFMWire` runs
  on** (#1754): `make hw-test HW_TFM=1` hands it to the test as
  `TFW_HW_TFM_BOARDS`, and the test keeps no list of its own.
- Every Go file of `xkms/`, and `sdk/go/noprivatekey_test.go`, carries the SPDX
  licence lines (#1754).
