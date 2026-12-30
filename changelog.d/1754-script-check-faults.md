### Fixed

- **Five script checks no longer miss a case or end in a traceback** (Refs
  #1754). The AVR stack check refuses an interrupt handler that enables
  interrupts in any function it can reach, not only on its deepest path.
  `deps-check toolchain` counts an upstream answer with no token, digest or
  codename, one cut short, or one that is not text, as a failed lookup and goes
  on to the next pin. `make optee-run` reports a QEMU that exits while a line
  is typed at it, and documents how its message tells a guest command's status
  125 from a failed run. `scripts/tfm-layout-check.sh` refuses a layout that
  puts BL2 and the non-secure image at the same flash offset. The Dockerfile
  retry test states which downloads its rule covers.
