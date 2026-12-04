### Fixed

- **`TestTCPDeviceStalledFrame` no longer races the wall clock** (DS-11412).
  The SDK's `Device` takes `WithClock`, the clock `Do` and the boot wait read
  their deadlines and `TimeoutError.Elapsed` from (default: the real time).
  The test's stalled stream steps that clock past the read deadline on each
  read that finds nothing, so a loaded runner can no longer time `Do` out
  before its first read.
