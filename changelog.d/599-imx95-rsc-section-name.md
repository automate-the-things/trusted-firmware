### Added

- **The i.MX 95 resource table is tested to sit in the section the kernel
  looks for** (#599). `test/unit/test_imx95_rsc_table.c` reads its own ELF
  section headers: the table is the whole of the 16-byte `.resource_table`
  section, from its first byte, and the section is allocated and read-only,
  not writable data and not code (`src/hal/cortex-m/imx95/rsc_table.c`). Test
  only; the table is unchanged.
