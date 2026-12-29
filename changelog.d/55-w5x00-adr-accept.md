### Changed

- **The wire protocol over a WIZnet W5100 or W5500 ADR is ACCEPTED** (#55,
  owner ruling 1881 TF-1). The row's plan records the owner's answers: the
  Mega's shield is a W5100, its soft-root enrolment runs on a development
  identity, the DHCP lease renews on socket 1 beside the connection
  (Q-DHCP-1), and `DHCP=1` (off), `SYS_INFO` (off the Ethernet allow-list) and
  `tfw.DerivedMAC`'s `id` (the serial) keep their defaults. The ADR's 328P
  budget section and follow-ups record option (a), which the owner rulings of
  2026-10-17 settle (not 1881), and the answers. The run on
  the Mega, its enrolment and the seam end to end still need the bench.
