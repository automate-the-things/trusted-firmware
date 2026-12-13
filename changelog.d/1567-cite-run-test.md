### Fixed

- **The doc-cite check counts a cited C test only when something runs it** (#1567): `scripts/doc-cite-check.py` used to accept a C `void test_x(` definition alone. A C test now also needs a Unity runner's `RUN_TEST(test_x)` (an optional line argument is allowed) or a harness `main` that calls it as a statement, such as `test/integration/simavr/boot_harness.c`. A doc that cites a C test no runner registers is reported the same way as one that cites a missing test. Go and Python names are checked as before.
