### Fixed

- **Two races between avr backends on one device** (Refs #1754). A backend
  built on a device already in use set the device's timeout while another
  backend's command was running, and so changed that command's deadline; it
  now sets it under the lock the two share. A `Close` during a running call
  dropped that shared lock, so a backend built next on the same device got a
  lock of its own and could take the running call's reply; the lock now lasts
  until the call ends.

### Changed

- **The `xkms/` files state their own licence and what the code does now**
  (Refs #1754). The files that said they were part of go-xkms carry the SPDX
  lines, and the comments name go-xkms's decoder for claim 273 and the order
  of `AttestKey`'s checks. A device whose crypto tier the host cannot classify
  is logged just before the "avr device attached" line instead of just after.
  The enrolment test for the certificate alone attests over a serial and a TCP
  link to the simulator.
