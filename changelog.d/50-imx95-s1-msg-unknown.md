### Fixed

- **The i.MX 95 M7's S1 intake no longer matches an unknown message id**
  (#50). With S1's SCMI protocol id set and its message id still 0, a System
  Manager notification of that protocol with message id 0 was counted as a
  tamper event; an id of 0 now never matches, as the board profile says. The
  board's ids are both zero, so nothing changes on the board yet.
