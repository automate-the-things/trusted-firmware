#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Put a content-tagged devcontainer image on the Docker daemon, building it only when no copy of it exists.
#
# IMAGE_BUILD=never is for a job that uses an image another job of its run
# builds: with no copy to take, the script fails and names that job; it never
# builds. On github.com such a job hands over, for its own image family, what
# the run settled once:
#   IMAGE_ID (+ IMAGE_TAR)  the builder job's image id, and the downloaded
#                           file that holds it when this daemon lacks it. No
#                           other image is taken in its place.
#   IMAGE_REF               the digest reference of main's published build.
# Jobs that share a daemon load or pull one at a time, under a lock on the
# host (IMAGE_LOCK_WAIT seconds at most), so the later ones find the image.
set -euo pipefail
here=$(dirname "$0")

target=${1:-}
image=${2:-}
trusted=${3:-}
if [ -z "$target" ] || [ -z "$image" ]; then
  echo "usage: $0 <make-target> <image> [<trusted-image>]" >&2
  exit 2
fi

have() { docker image inspect "$1" >/dev/null 2>&1; }
adopt() {
  [ "$1" = "$image" ] || "$here/docker-tag.sh" "$1" "$image"
  echo "==> $image: reused $2, not built"
}
family=${target#docker-build-}
refuse() {
  local mark="==> "
  [ "${GITHUB_ACTIONS:-}" != true ] || mark="::error::"
  echo "$mark$image: $1; this job does not build it, the job $family-image does" >&2
  exit 1
}
# The lock only saves work: without flock, a lock directory this job can write
# or a turn inside the bound, the job goes on alone.
take_turn() {
  local lock="${CI_HOST_CACHE:-/tmp}/tfw-image-$family-${image##*:}.lock"
  command -v flock >/dev/null 2>&1 && ( : >>"$lock" ) 2>/dev/null || return 0
  exec 9>>"$lock"
  flock -w "${IMAGE_LOCK_WAIT:-900}" 9 || echo "warn  $image: no turn at $lock; going on without it"
}

case ${IMAGE_BUILD:-} in
  '' | never) ;;
  *) echo "$0: IMAGE_BUILD is 'never' or unset, not '$IMAGE_BUILD'" >&2; exit 2 ;;
esac
if [ "${IMAGE_BUILD:-}" = never ] && [ "${GITHUB_SERVER_URL:-}" = https://github.com ]; then
  if [ -n "${IMAGE_ID:-}" ]; then
    take_turn
    # An id names the content, so whoever left it on the daemon, it is the
    # builder's image; the tag may have moved to another run's build.
    if have "$IMAGE_ID"; then
      adopt "$IMAGE_ID" "this run's build $IMAGE_ID from the daemon"
      exit 0
    fi
    [ -s "${IMAGE_TAR:-}" ] || refuse "this run's build $IMAGE_ID is not on the daemon and its download did not arrive"
    env -u IMAGE_REF "$here/ci-image-cache.sh" pull "$family" || refuse "this run's build $IMAGE_ID did not load"
    exit 0
  fi
  if [ -n "${IMAGE_REF:-}" ]; then
    take_turn
    # A pull request job may use what the daemon holds under the tag. A main
    # or merge queue job may not: a pull request job can leave any image
    # under any tag, so the pull below holds the tag to main's digest.
    if [ "${CI_CACHE_CLASS:-}" = pr ]; then
      if have "$image"; then
        echo "==> $image: on the daemon, not built"
        exit 0
      fi
      if [ -n "$trusted" ] && have "$trusted"; then
        adopt "$trusted" "$trusted from the daemon"
        exit 0
      fi
    fi
    if ! env -u IMAGE_TAR -u IMAGE_ID "$here/ci-image-cache.sh" pull "$family" || ! have "$image"; then
      refuse "main's build $IMAGE_REF could not be pulled"
    fi
    echo "==> $image: main's build from ghcr.io, not built"
    exit 0
  fi
fi

if have "$image"; then
  echo "==> $image: on the daemon, not built"
  exit 0
fi
if [ -n "$trusted" ] && have "$trusted"; then
  adopt "$trusted" "$trusted from the daemon"
  exit 0
fi
# On github.com, with the job's GITHUB_TOKEN as GHCR_TOKEN (packages: read):
# main's build of the same content hash from ghcr.io, `<family>:<hash>-main`,
# which only toolchain-image.yml writes, on main (scripts/ci-image-cache.sh
# v9). A pull request or merge queue run that changes an input of the hash
# misses and builds below; the job never takes an image of other inputs.
if [ "${GITHUB_SERVER_URL:-}" = https://github.com ] && [ -n "${GHCR_TOKEN:-}" ]; then
  case $family in
    toolchain | esp32 | optee)
      if env -u IMAGE_REF -u IMAGE_TAR -u IMAGE_ID "$here/ci-image-cache.sh" pull "$family"; then
        have "$image" || { echo "==> $image: the ghcr.io pull did not leave it on the daemon" >&2; exit 1; }
        echo "==> $image: main's build from ghcr.io, not built"
        exit 0
      fi
      ;;
  esac
fi
if [ "${IMAGE_PULL:-0}" = 1 ]; then
  for ref in "$image" ${trusted:+"$trusted"}; do
    if docker pull -q "$ref" >/dev/null 2>&1; then
      adopt "$ref" "$ref from the registry"
      exit 0
    fi
  done
  [ "${IMAGE_BUILD:-}" != never ] || refuse "not on the daemon or the registry"
  echo "==> $image: not on the daemon or the registry, building"
else
  [ "${IMAGE_BUILD:-}" != never ] || refuse "not on the daemon, and no registry gave it"
  echo "==> $image: not on the daemon, building (IMAGE_PULL unset: no registry)"
fi

make --no-print-directory "$target"

if [ "${IMAGE_PUSH:-0}" = 1 ]; then
  for ref in "$image" ${IMAGE_CACHE_REF:+"$IMAGE_CACHE_REF"}; do
    [ "$ref" = "$image" ] || "$here/docker-tag.sh" "$image" "$ref"
    if docker push -q "$ref" >/dev/null 2>&1; then
      echo "==> pushed $ref"
    else
      echo "warn  push of $ref refused: the next cold run builds it again"
    fi
  done
fi
