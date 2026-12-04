### Fixed

- **The runner-label test fails closed on a workflow written as a root flow
  mapping** (#615). A document whose root is a flow collection
  (`{on: push, jobs: {build: {runs-on: x}}}`) is not parsed; it is reported
  as `<runs-on in a flow mapping>`, so its labels never pass unchecked.
