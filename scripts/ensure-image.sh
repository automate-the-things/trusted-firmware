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
#   IMAGE_ID_FILE           a file to write the id of the image taken to. The
#                           tag may name another run's image a moment later;
#                           the id cannot, so the job runs the image by it.
# Jobs that share a daemon load or pull one at a time, under a lock on the
# host (IMAGE_LOCK_WAIT seconds at most), so the later ones find the image.
#
# --look, with IMAGE_ID set, comes before a job downloads IMAGE_TAR: it exits
# 0 when the daemon holds that image and 1 when the job has to download it. It
# waits for the turn first, and on a miss leaves the turn with a background
# process that waits on the fifo IMAGE_TURN_FILE, so that the job's download,
# a step of its own, falls inside it. The call that then takes the image
# (same IMAGE_TURN_FILE) ends the turn; so does IMAGE_TURN_MAX seconds.
#
# With run tags (CI_IMAGE_RUN_TAG=1 off a GitHub-hosted runner) such a job
# sets no shared tag: scripts/ci-image-once.sh records the id as this run's
# image, which also keeps it on the daemon while the run needs it. Where
# <image> itself is a run tag, because ci-image-once.sh runs this script as
# its build, a registry still gives and takes the image by the shared name: a
# run tag means nothing on another host.
set -euo pipefail
here=$(dirname "$0")

look=
if [ "${1:-}" = --look ]; then look=1; shift; fi
target=${1:-}
image=${2:-}
trusted=${3:-}
if [ -z "$target" ] || [ -z "$image" ] || { [ -n "$look" ] && [ -z "${IMAGE_ID:-}" ]; }; then
  echo "usage: $0 <make-target> <image> [<trusted-image>], or IMAGE_ID=<id> $0 --look <make-target> <image>" >&2
  exit 2
fi

runtag=
shared=$image
if [ "${CI_IMAGE_RUN_TAG:-}" = 1 ] && [ "${RUNNER_ENVIRONMENT:-}" != github-hosted ]; then
  shared=${image%"-r${GITHUB_RUN_ID:-0}-${GITHUB_RUN_ATTEMPT:-1}"}
  # The job goes on by the id, so without the script it lacks nothing.
  [ ! -x "$here/ci-image-once.sh" ] || runtag=1
fi

have() { docker image inspect "$1" >/dev/null 2>&1; }
adopt() {
  [ "$1" = "$image" ] || "$here/docker-tag.sh" "$1" "$image"
  echo "==> $image: reused $2, not built"
}
# claim <id>: the image a job took by id or digest becomes the run's.
claim() {
  if [ -n "$runtag" ]; then
    "$here/ci-image-once.sh" record "$image" "$1"
  else
    "$here/docker-tag.sh" "$1" "$image"
  fi
}
use() {
  claim "$1" || refuse "$2 could not be kept on the daemon"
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
turn=
take_turn() {
  local lock="${CI_HOST_CACHE:-/tmp}/tfw-image-$family-${image##*:}.lock"
  # --look took the turn and its background process still holds it.
  [ ! -p "${IMAGE_TURN_FILE:-}" ] || return 0
  command -v flock >/dev/null 2>&1 && ( : >>"$lock" ) 2>/dev/null || return 0
  exec 9>>"$lock"
  if flock -w "${IMAGE_LOCK_WAIT:-900}" 9; then
    turn=1
  else
    echo "warn  $image: no turn at $lock; going on without it"
  fi
}
# The lock belongs to the open file 9, so a child that inherits it holds the
# turn after this script ends. The runner ends the child with the job.
leave_turn() {
  [ -n "$turn" ] && [ -n "${IMAGE_TURN_FILE:-}" ] || return 0
  rm -f "${IMAGE_TURN_FILE:?}"
  mkfifo "$IMAGE_TURN_FILE" || return 0
  exec 8<>"$IMAGE_TURN_FILE"
  # shellcheck disable=SC2016 # the child expands its own arguments
  nohup bash -c 'read -r -t "$1" -u 8 _; rm -f "${2:?}"' _ \
    "${IMAGE_TURN_MAX:-1800}" "$IMAGE_TURN_FILE" </dev/null >/dev/null 2>&1 &
}

if [ -n "$look" ]; then
  ! have "$IMAGE_ID" || exit 0
  take_turn
  # The job whose turn it was may have loaded it.
  ! have "$IMAGE_ID" || exit 0
  leave_turn
  exit 1
fi

taken=
finish() {
  local rc=$?
  # <> does not block when the process that held the turn is gone.
  if [ -p "${IMAGE_TURN_FILE:-}" ]; then
    echo end 1<>"$IMAGE_TURN_FILE" || true
  fi
  if [ "$rc" = 0 ] && [ -n "${IMAGE_ID_FILE:-}" ]; then
    [ -n "$taken" ] || taken=$(id_of "$image") || taken=
    if [ -n "$taken" ]; then
      printf '%s\n' "$taken" > "${IMAGE_ID_FILE:?}" || rc=1
    else
      echo "$image: the daemon gives no id for it" >&2
      rc=1
    fi
  fi
  exit "$rc"
}
id_of() { docker image inspect -f '{{.Id}}' "$1" 2>/dev/null; }
trap finish EXIT

case ${IMAGE_BUILD:-} in
  '' | never) ;;
  *) echo "$0: IMAGE_BUILD is 'never' or unset, not '$IMAGE_BUILD'" >&2; exit 2 ;;
esac
if [ "${IMAGE_BUILD:-}" = never ] && [ "${GITHUB_SERVER_URL:-}" = https://github.com ]; then
  if [ -n "${IMAGE_ID:-}" ]; then
    taken=$IMAGE_ID
    take_turn
    # An id names the content, so whoever left it on the daemon, it is the
    # builder's image; the tag may have moved to another run's build.
    if have "$IMAGE_ID"; then
      use "$IMAGE_ID" "this run's build $IMAGE_ID from the daemon"
      exit 0
    fi
    [ -s "${IMAGE_TAR:-}" ] || refuse "this run's build $IMAGE_ID is not on the daemon and its download did not arrive"
    # The file may carry no tag: the script looks the image up under the name
    # `make <family>-image` prints, which is the id here.
    env -u IMAGE_REF "${family^^}_IMAGE=$IMAGE_ID" "$here/ci-image-cache.sh" pull "$family" \
      || refuse "this run's build $IMAGE_ID did not load"
    use "$IMAGE_ID" "this run's build $IMAGE_ID from its file"
    exit 0
  fi
  if [ -n "${IMAGE_REF:-}" ]; then
    take_turn
    # Any job can leave any image under any tag, so a tag on the daemon does
    # not say whose image it names. The daemon knows an image by a digest
    # reference only when it was pulled by that digest: a pull request job
    # may use that one.
    if [ "${CI_CACHE_CLASS:-}" = pr ] && taken=$(id_of "$IMAGE_REF"); then
      use "$taken" "main's build $IMAGE_REF from the daemon"
      exit 0
    fi
    # Pulled under a name of this job's own: under the shared tag the script
    # takes a held image without a pull in a pull request job, and another
    # job can move that tag before its id is read. That name gets no run tag,
    # which nothing would remove.
    own="$image-pull-${IMAGE_BUILD_ID:-build}-$$"
    if ! env -u IMAGE_TAR -u IMAGE_ID -u CI_IMAGE_RUN_TAG "${family^^}_IMAGE=$own" \
      "$here/ci-image-cache.sh" pull "$family" \
      || ! taken=$(id_of "$own"); then
      refuse "main's build $IMAGE_REF could not be pulled"
    fi
    if ! claim "$taken"; then
      docker image rm "$own" >/dev/null 2>&1 || true
      refuse "main's build $IMAGE_REF could not be kept on the daemon"
    fi
    docker image rm "$own" >/dev/null 2>&1 || true   # untags only: $image keeps the image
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
  for ref in "$shared" ${trusted:+"$trusted"}; do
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
  for ref in "$shared" ${IMAGE_CACHE_REF:+"$IMAGE_CACHE_REF"}; do
    [ "$ref" = "$image" ] || "$here/docker-tag.sh" "$image" "$ref"
    if docker push -q "$ref" >/dev/null 2>&1; then
      echo "==> pushed $ref"
    else
      echo "warn  push of $ref refused: the next cold run builds it again"
    fi
  done
fi
