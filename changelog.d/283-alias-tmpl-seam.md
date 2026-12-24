### Changed

- **The alias certificate's claims-set template sits behind a seam** (row
  `xkms-adapter`, #283). The TBS prefix, the software root's prefix and the
  step tables move unchanged from `src/caps/alias.c` to
  `src/caps/alias_tmpl_v1.c`, behind `src/caps/alias_tmpl.h`; `alias.c` and
  `csr.c` read them through the header, and the build picks the template file.
  No certificate or CSR byte changes: the pinned version-1 vectors pass as
  before. This prepares a second claims-set version for images that keep the
  security-event record. Every number that differs between claims-set
  versions (the claims length, the prefix lengths, the UEID's offset in the
  claims set that the CSR's PermanentIdentifier reads, the CSR's length forms
  and the step counts) comes from the selected version's header, so a new
  version is file selection only (#1404). Version 2's prefixes are sized by
  their initializers and asserted against those lengths, so a short one fails
  the build, and a host test verifies a minted version-2 certificate's
  signature over the TBS bytes it pages out. The simulators stay on version 1
  by default until go-xkms accepts version 2 and `xkms/` requires it
  (`TFWSIM_ALIAS_TMPL=v2` selects version 2 for them before then).
