### Fixed

- **`make verify-vectors` compares the reply, evidence and trailer vectors byte
  for byte** (Refs #1713): the SYS_INFO, CAPS, APP_INFO, APP_CMD, application
  evidence and image trailer vectors were compared as quoted text, five of them
  without regard to case, so a printable character that changed only its case
  passed. SYS_INFO replies were compared without their names. Each vector is now
  `\xHH` throughout or refused by name, and all are compared by name and value.
