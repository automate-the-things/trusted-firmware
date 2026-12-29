#!/usr/bin/env bash
# in-toolchain-template: v10 (v9 was ci-template v1.90.0; v8 was ci-template v1.85.3; v7 was v1.85.0; v6 was v1.36; v5 was v1.34.1).
# v10: two host bounds. IN_IMAGE_CPUS_MAX (default 8) caps --cpus, GOMAXPROCS
# and -p: a runner with no CPU quota otherwise gives the stage every core of the
# host. CI_CGROUP_PARENT (default ci.slice) is the container's --cgroup-parent,
# so the host's CI slice bounds all stages together.
# v9: the pids bound is 16384 (it was 4096). It counts threads, and on a host
# with many cores a parallel build passed 4096, so a fork failed with
# "resource temporarily unavailable". It bounds a runaway process; it is not a
# tuning setting.
# Run a command in the toolchain image against a copy of the checkout.
set -euo pipefail

if [ "$#" -lt 2 ]; then
  echo "usage: $0 <image> <command...>" >&2
  exit 2
fi
image=$1
shift
network=${IN_IMAGE_NETWORK:-none}
case $network in
  none | bridge) ;;
  *) echo "IN_IMAGE_NETWORK must be none or bridge: $network" >&2; exit 2 ;;
esac

uid=${IN_IMAGE_UID:-10001}
case $uid in
  "" | 0* | *[!0-9]*) echo "IN_IMAGE_UID must be a non-root numeric uid: $uid" >&2; exit 2 ;;
esac
prefix=${CI_STACK_PREFIX:-$(basename "$PWD")-ci-}
name="${prefix}tc-$$-${RANDOM}"
cache=${CI_CACHE:-on}
case $cache in
  on | off) ;;
  *) echo "CI_CACHE must be on or off: $cache" >&2; exit 2 ;;
esac
class=${CI_CACHE_CLASS:-pr}
case $class in
  pr | mq | main) ;;
  *) echo "CI_CACHE_CLASS must be pr, mq or main: $class" >&2; exit 2 ;;
esac
cache_host='' cache_ctr='' # CUSTOMIZE: IN_IMAGE_CACHE, above
if [ -n "${IN_IMAGE_CACHE:-}" ]; then
  cache_host=${IN_IMAGE_CACHE%:*}
  cache_ctr=${IN_IMAGE_CACHE##*:}
  case $cache_host:$cache_ctr in
    /*:/*) ;;
    *) echo "IN_IMAGE_CACHE must be <absolute runner dir>:<absolute container dir>: $IN_IMAGE_CACHE" >&2; exit 2 ;;
  esac
  # The restore below sends the tree under ${cache_ctr##*/} into
  # ${cache_ctr%/*}: a top-level path has no parent and a trailing slash no name.
  if [ -z "${cache_ctr%/*}" ] || [ -z "${cache_ctr##*/}" ]; then
    echo "IN_IMAGE_CACHE container dir must be below a top-level dir, without a trailing /: $IN_IMAGE_CACHE" >&2
    exit 2
  fi
fi
cache_save=${IN_IMAGE_CACHE_SAVE:-0}
case $cache_save in
  0 | 1) ;;
  *) echo "IN_IMAGE_CACHE_SAVE must be 0 or 1: $cache_save" >&2; exit 2 ;;
esac
cpus=${IN_IMAGE_CPUS:-}
if [ -z "$cpus" ]; then
  quota=max period=100000
  if [ -r /sys/fs/cgroup/cpu.max ]; then read -r quota period < /sys/fs/cgroup/cpu.max; fi
  case $quota in
    max | "" | *[!0-9]*) cpus=$(nproc) ;;
    *) cpus=$(((quota + period - 1) / period)) ;;
  esac
fi
# require_cpu_count exits 2 unless $2 is a decimal integer from 1 to 999999
# with no leading zero: a longer value would make the -gt below fail quietly.
require_cpu_count() {
  if ! [[ $2 =~ ^[1-9][0-9]{0,5}$ ]]; then
    echo "$1 must be a positive integer from 1 to 999999: $2" >&2
    exit 2
  fi
}
require_cpu_count IN_IMAGE_CPUS "$cpus"
# v10: the cap holds whatever the cgroup, nproc or IN_IMAGE_CPUS gives.
cpus_max=${IN_IMAGE_CPUS_MAX:-8}
require_cpu_count IN_IMAGE_CPUS_MAX "$cpus_max"
if [ "$cpus" -gt "$cpus_max" ]; then cpus=$cpus_max; fi
# v10: set CI_CGROUP_PARENT empty to pass no --cgroup-parent. Each /-separated
# part starts with a letter, a digit or an underscore, so an empty, dot or
# dash-led part is refused.
cgroup_parent=${CI_CGROUP_PARENT-ci.slice}
cgroup_parent_re='^/?[A-Za-z0-9_][A-Za-z0-9_.@:-]*(/[A-Za-z0-9_][A-Za-z0-9_.@:-]*)*$'
if [ -n "$cgroup_parent" ] && ! [[ $cgroup_parent =~ $cgroup_parent_re ]]; then
  echo "CI_CGROUP_PARENT must be a cgroup name or path such as ci.slice or /ci/builds, or empty: $cgroup_parent" >&2
  exit 2
fi
# CUSTOMIZE: the daemon refuses --cpus above its own CPU count, and the job container can
# see more CPUs than the daemon that runs the stage (a pooled runner host), so
# the bound is capped at the daemon's NCPU when the daemon reports one.
if ! daemon_cpus=$(docker info --format '{{.NCPU}}' 2>/dev/null); then daemon_cpus=; fi
case $daemon_cpus in
  "" | 0 | *[!0-9]*) ;;
  *) if [ "$cpus" -gt "$daemon_cpus" ]; then cpus=$daemon_cpus; fi ;;
esac
memory=${IN_IMAGE_MEMORY:-}
if [ -z "$memory" ]; then
  limit=max
  if [ -r /sys/fs/cgroup/memory.max ]; then read -r limit < /sys/fs/cgroup/memory.max; fi
  case $limit in
    max | "" | *[!0-9]*) memory=8g ;;
    *) memory=$limit ;;
  esac
fi
if ! [[ $memory =~ ^[1-9][0-9]*[mg]?$ ]]; then
  echo "IN_IMAGE_MEMORY must be a size in bytes, m or g, e.g. 16g: $memory" >&2
  exit 2
fi
args=(
  --name "$name"
  --cpus "$cpus"
  --env GOMAXPROCS="$cpus"
  --env GOFLAGS="-p=$cpus"
  --init
  --cap-drop ALL
  --security-opt no-new-privileges:true
  --pids-limit 16384
  --memory "$memory"
  --memory-swap "$memory"
  --ulimit memlock=67108864:67108864
  --ulimit core=1048576:1048576
  --ulimit nofile=65536:65536
  --tmpfs "/tmp:rw,exec,nosuid,nodev,size=3g,mode=1777"
  --network "$network"
  --user "$uid:$uid"
  --workdir /src
  --env HOME=/tmp
  --env CI="${CI:-}"
  # CUSTOMIZE (trusted-firmware): trivy's databases (the Java one is near
  # 1 GB) and every tool's temporary files go under /var/tmp (mode 1777) in
  # the container's own writable layer: on disk, not in the /tmp tmpfs, whose
  # RAM-backed 3 GB go-xkms's dependency tree overfilled in xkms-security
  # (CI runs 53647, 53668). The layer goes with the container, so cleanup
  # removes them. The Go caches are in v2's volumes below.
  --env TRIVY_CACHE_DIR=/var/tmp/trivy
  --env TMPDIR=/var/tmp
  --env GOTMPDIR=/var/tmp
)
if [ -n "$cgroup_parent" ]; then args+=(--cgroup-parent "$cgroup_parent"); fi
modcache=/var/tmp/gomodcache # CUSTOMIZE: /var/tmp, above
if [ "$cache" = on ] && [ -n "${CI_GO_CACHE_DIR:-}" ]; then
  case $CI_GO_CACHE_DIR in
    /*) ;;
    *) echo "CI_GO_CACHE_DIR must be an absolute path: $CI_GO_CACHE_DIR" >&2; exit 2 ;;
  esac
  mkdir -p "$CI_GO_CACHE_DIR/gobuild" "$CI_GO_CACHE_DIR/golangci" "$CI_GO_CACHE_DIR/gomod"
  docker run --rm --network none --cap-drop ALL --cap-add CHOWN \
    --security-opt no-new-privileges:true --user 0:0 -v "$CI_GO_CACHE_DIR:/c" \
    "$image" chown -R "$uid:$uid" /c/gobuild /c/golangci /c/gomod >/dev/null
  args+=(
    -v "$CI_GO_CACHE_DIR/gobuild:/cache/gobuild" --env GOCACHE=/cache/gobuild
    -v "$CI_GO_CACHE_DIR/golangci:/cache/golangci" --env GOLANGCI_LINT_CACHE=/cache/golangci
  )
  if [ "$network" = bridge ]; then
    args+=(-v "$CI_GO_CACHE_DIR/gomod:/cache/gomod")
    modcache=/cache/gomod
  fi
elif [ "$cache" = on ]; then
  vols="${prefix}cache-${class}"
  main="${prefix}cache-main"
  seed=
  if [ "$class" != main ]; then
    # v8 (ci-template v1.85.3 (3)): a pr or mq volume is seeded from main's
    # when it is empty, or nearly empty: under 512 MiB and under a quarter of
    # main's (a run that wrote a little before main's cache existed would
    # otherwise keep its class cold for good). The sizes are du's KiB.
    seed="for k in gobuild golangci gomod; do [ -d /m/\$k ] || continue; "
    seed+="c=\$(du -sk /c/\$k 2>/dev/null | cut -f1); m=\$(du -sk /m/\$k 2>/dev/null | cut -f1); "
    seed+="if [ -z \"\$(ls -A /c/\$k 2>/dev/null)\" ] || { [ \"\${c:-0}\" -lt 524288 ] && [ \$((\${c:-0} * 4)) -lt \"\${m:-0}\" ]; }; then "
    seed+="cp -a /m/\$k/. /c/\$k/ 2>/dev/null || true; fi; done; "
  fi
  margs=()
  if [ -n "$seed" ]; then
    margs=(-v "$main-gobuild:/m/gobuild:ro" -v "$main-golangci:/m/golangci:ro" -v "$main-gomod:/m/gomod:ro")
  fi
  docker run --rm --network none --cap-drop ALL --cap-add CHOWN \
    --security-opt no-new-privileges:true --user 0:0 \
    -v "$vols-gobuild:/c/gobuild" -v "$vols-golangci:/c/golangci" -v "$vols-gomod:/c/gomod" "${margs[@]}" \
    "$image" sh -c "${seed}for d in /c/*; do [ \"\$(stat -c %u:%g \"\$d\")\" = $uid:$uid ] || chown -R $uid:$uid \"\$d\"; done" >/dev/null
  args+=(
    -v "$vols-gobuild:/cache/gobuild" --env GOCACHE=/cache/gobuild
    -v "$vols-golangci:/cache/golangci" --env GOLANGCI_LINT_CACHE=/cache/golangci
  )
  if [ "$network" = bridge ]; then
    args+=(-v "$vols-gomod:/cache/gomod")
    modcache=/cache/gomod
  fi
else
  # CUSTOMIZE (trusted-firmware): with CI_CACHE=off, the Go build and
  # golangci-lint caches go under /var/tmp, as above.
  args+=(--env GOCACHE=/var/tmp/gocache --env GOLANGCI_LINT_CACHE=/var/tmp/golangci-lint)
fi
if [ "$network" = bridge ]; then
  # The baked module cache is read-only to the run's user and holds only the
  # root module's build list; the nested modules deps-check walks fetch more.
  args+=(--env "GOPROXY=${DEVCACHE_GOPROXY:+$DEVCACHE_GOPROXY|}https://proxy.golang.org" --env "GOMODCACHE=$modcache")
  # ci-template v1.36: the Trivy database repositories the runner sets (the
  # dev-cache ghcr mirror on the LAN first, the public ones after) travel
  # with the stage, so `make security` and `trivy image` fetch the vulnerability
  # and Java databases from the LAN instead of the internet.
  for v in GOPRIVATE GIT_CONFIG_COUNT GIT_CONFIG_KEY_0 GIT_CONFIG_VALUE_0 \
    TRIVY_DB_REPOSITORY TRIVY_JAVA_DB_REPOSITORY TRIVY_INSECURE; do
    if [ -n "${!v:-}" ]; then args+=(--env "$v"); fi
  done
fi

stage= # CUSTOMIZE: the worktree stage below
cleanup() {
  docker rm -f -v "$name" >/dev/null 2>&1 || true
  if [ -n "$stage" ]; then rm -rf "$stage"; fi
}
trap cleanup EXIT

# The scratch directory is checked in the container first (v4), so a missing
# or unwritable one fails the stage here by name, not later as ENOSPC or EACCES.
# shellcheck disable=SC2016 # expands in the container, not here
guard='[ -d "$TMPDIR" ] && [ -w "$TMPDIR" ] || { echo "in-toolchain-image: scratch directory $TMPDIR is missing or not writable" >&2; exit 2; }'
docker create "${args[@]}" "$image" sh -c "$guard; $*" >/dev/null
if [ -f .git ]; then
  # CUSTOMIZE (trusted-firmware): a git worktree, where this repo's work
  # happens: `.git` is a file pointing at a git dir outside the checkout,
  # which the container does not have, and build, test and security run git.
  # Stream in a standalone .git instead: the common git dir (objects, refs,
  # config) without the other worktrees, this worktree's HEAD and index, the
  # objects of any alternates folded in, and core.bare off in case the common
  # dir is a bare repository.
  gitdir=$(git rev-parse --absolute-git-dir)
  common=$(git rev-parse --path-format=absolute --git-common-dir)
  stage=$(mktemp -d)
  cp -a "$common/." "$stage/.git/"
  rm -rf "$stage/.git/worktrees"
  cp -a "$gitdir/HEAD" "$stage/.git/HEAD"
  if [ -f "$gitdir/index" ]; then cp -a "$gitdir/index" "$stage/.git/index"; fi
  if [ -f "$stage/.git/objects/info/alternates" ]; then
    while IFS= read -r alt; do
      case $alt in '' | '#'*) continue ;; esac
      case $alt in /*) ;; *) alt="$common/objects/$alt" ;; esac
      cp -a -n "$alt/." "$stage/.git/objects/"
    done <"$stage/.git/objects/info/alternates"
    rm -f "$stage/.git/objects/info/alternates"
  fi
  git config --file "$stage/.git/config" core.bare false
  tar -C "$PWD" --owner="$uid" --group="$uid" --numeric-owner --exclude=./.git -cf - . |
    docker cp -a - "$name:/src"
  tar -C "$stage" --owner="$uid" --group="$uid" --numeric-owner -cf - .git |
    docker cp -a - "$name:/src"
else
  tar -C "$PWD" --owner="$uid" --group="$uid" --numeric-owner -cf - . |
    docker cp -a - "$name:/src"
fi
if [ -n "$cache_host" ] && [ -d "$cache_host" ]; then # CUSTOMIZE: IN_IMAGE_CACHE
  # docker cp - needs an existing directory, and the container has no
  # $cache_ctr yet: send the tree under its own name into the parent.
  tar -C "$cache_host" --owner="$uid" --group="$uid" --numeric-owner \
    --transform "s,^\.,${cache_ctr##*/},S" -cf - . |
    docker cp -a - "$name:${cache_ctr%/*}"
fi
rc=0
docker start -a "$name" || rc=$?
if [ -n "$cache_host" ] && [ "$cache_save" = 1 ]; then # CUSTOMIZE: IN_IMAGE_CACHE
  rm -rf "$cache_host"
  mkdir -p "$cache_host"
  docker cp "$name:$cache_ctr" - | tar -C "$cache_host" --strip-components=1 -xf -
fi
(exit "$rc") # the command's status, as `docker start -a` returned it
