### Changed

- **A toolchain stage takes at most 8 CPUs and runs in the host's CI slice**
  (`scripts/in-toolchain-image.sh` v10). A runner with no CPU quota gave one
  stage every core of its host. `IN_IMAGE_CPUS_MAX` (default 8) caps the
  container's CPUs, `GOMAXPROCS` and `go -p`; `CI_CGROUP_PARENT` (default
  `ci.slice`) is the container's cgroup parent, and an empty value sets none. A
  bad value of either ends the script with status 2 before docker is called.
