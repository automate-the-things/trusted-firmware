### Fixed

- **`provenance-one` publishes only a HEX that is its ELF's conversion (#1555).** It converts the ELF it copied with the build's objcopy and flags, and publishes nothing when the HEX it copied is not that conversion. An ELF and a HEX written by two different builds, both stable while they were read, used to be published as one image.
- **The HEX stamp and the version-3 tag-id digest every file objcopy reads (#1555).** `scripts/file_digests.py` reads only the words after objcopy's own name, so `ARCH_OBJCOPY="env -- objcopy"` no longer hides an `--add-section` payload. It also takes the argument of an option that reads no file (`--prefix-symbols`, `-R`) as that argument, never as an option of its own.
