### Changed

- **A push to main the merge queue already proved skips the full tier** (#1368,
  ci-template v1.72 main proof). On github.com the preflight guard reads this
  workflow's successful merge_group run on the push's own commit; if its CI
  Gate and Integration jobs succeeded, the verdict is `proven`: image,
  lint-gates, integration and soak skip (and the jobs that need the image with
  them), and CI Gate passes, naming the proving run. A push with no such run
  (a direct merge that bypassed the queue), or whose proof cannot be read,
  runs the full tier as before; the nightly schedule run is never proven.
