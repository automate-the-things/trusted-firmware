### Fixed

- **The i.MX 95 M7's SCMI RESET clears its reserved flag bits** (#50). A
  flags word with any of bits 31 to 3 set went to the System Manager as
  given; only the autonomous, explicit-assert and asynchronous bits are now
  sent, as SYSTEM_POWER_STATE_SET and LMM_SHUTDOWN already clear theirs. The
  PHY reset hold sends explicit assert only, so its message does not change.
