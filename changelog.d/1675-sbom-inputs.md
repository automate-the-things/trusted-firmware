### Fixed

- **The SBOM of an ESP-IDF, TF-M or OP-TEE image names what the link placed,
  and refuses what it cannot name** (Refs #1675). An archive the linker
  discarded whole is no longer listed. An input counts whatever its suffix, so
  one such as `libv.a(driver.lo)` without an owner fails the build and is no
  longer left out. ST's drivers are accepted in the archives the table names,
  and in no other.
- **The SBOM of an ESP32 image lists a vendored tree when an object the link
  took from `libmain.a` read one of its files, a header included** (Refs
  #1675). It listed every source given to the build. An object without a valid
  record in ninja's dependency log fails the build.
- **A version pin of several words, of none, or one that `+=` adds to is
  refused** (Refs #1675). The SBOM gave `:=` or the first word as the version.
