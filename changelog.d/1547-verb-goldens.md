### Added

- **Every tfwctl verb has a golden of its output** (#1547): `netcfg`, `ota-stage` and the hsm verbs join the goldens in `sdk/go/cmd/tfwctl/testdata/`, and `TestGoldenCoversEveryDispatchedVerb` reads the verbs the dispatch code switches on and fails for one with neither a golden nor a named exemption (`ports`, answered before a device opens), or for a stale exemption. Test-only: no output changes.
