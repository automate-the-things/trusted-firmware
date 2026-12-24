### Added

- **`size-check` fails an ATmega328P image whose deepest stack path does not
  fit** (Refs #55). `scripts/avr-stack-depth.py` reads the linked image's
  disassembly, follows its call graph from the reset vector with the deepest
  interrupt on top, and compares the result with the stack between `__stack`
  and the end of static data; it prints the path and the bytes left. An
  indirect call with no entry in its table, and recursion, fail the check.
  A build that turns `TFW_FEATURE_ATTEST_CSR` on without
  `TFW_FEATURE_ALIAS_CERT` is refused at compile time.
