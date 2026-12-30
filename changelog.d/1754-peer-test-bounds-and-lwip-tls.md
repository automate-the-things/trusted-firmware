### Fixed

- **`make lwip-upstream-check` fails on every TLS error of the archive host** (#1754), not only on a certificate that does not verify. Any other TLS error was reported as `SKIP (no network: ...)` with exit 0. An unresolved name, a refused connection and a timeout, during the TLS handshake too, are still a SKIP.
- **The tests of a reset whose child holds its output no longer depend on how fast the machine starts it** (#1754): a hook killed before it had written its child's pid is run again with a longer bound. The QMP server of the open tests waits as long as the open it serves, and the test of refused dials ends when a dial too many is made.
- **The loopback servers of `scripts/test_lwip_upstream_check.py` have a deadline on each connection, and their threads a bounded stop** (#1754).
