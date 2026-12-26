### Added

- **The i.MX 95 M7's console asks for its clock** (#1440). Before it touches
  LPUART7 the firmware asks the System Manager to enable the UART's clock,
  then to route its pads; if either is refused the console stays off. The
  board profile carries the SCMI ids trusted-imx95 publishes for the M7.
  Host-tested; not run on the board.
