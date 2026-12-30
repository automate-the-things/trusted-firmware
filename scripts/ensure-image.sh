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
#                           A pull request job asks no registry where an
#                           earlier job of its run recorded that digest on
#                           this daemon; a job of any other trust class
#                           always pulls.
#   IMAGE_ID_FILE           a file to write the id of the image taken to. The
#                           tag may name another run's image a moment later;
#                           the id cannot, so the job runs the image by it.
# Jobs that share a daemon load or pull one at a time, so the later ones find
# the image. The lock is on the daemon, the one thing they surely share: a
# created, never-started container with one name for the image, as the build
# lock of scripts/ci-image-once.sh. A job waits IMAGE_LOCK_WAIT seconds (900)
# at most and then goes on alone. While the turn lasts, a background process
# makes a new container <lock>-beat0 or <lock>-beat1 every IMAGE_LOCK_BEAT
# seconds (30), in turn, so that one of the two is always there. A lock is
# stale, and the next job removes it, when neither it nor a beat is younger
# than IMAGE_LOCK_STALE seconds (300): its holder died. A dead lock no job
# waits for goes with scripts/reap-stale-ci-stacks.sh, whose age limit is
# above IMAGE_TURN_MAX, the longest a turn can last.
#
# --look, with IMAGE_ID set, comes before a job downloads IMAGE_TAR: it exits
# 0 when the daemon holds that image and 1 when the job has to download it. It
# waits for the turn first, and on a miss leaves the turn with a background
# process that waits on the fifo IMAGE_TURN_FILE, so that the job's download,
# a step of its own, falls inside it. The call that then takes the image
# (same IMAGE_TURN_FILE) ends the turn; so does IMAGE_TURN_MAX seconds (1800,
# a whole number).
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
run="r${GITHUB_RUN_ID:-0}-${GITHUB_RUN_ATTEMPT:-1}"
if [ "${CI_IMAGE_RUN_TAG:-}" = 1 ] && [ "${RUNNER_ENVIRONMENT:-}" != github-hosted ]; then
  shared=${image%"-$run"}
  # The job goes on by the id, so without the script it lacks nothing.
  [ ! -x "$here/ci-image-once.sh" ] || runtag=1
fi

have() { docker image inspect "$1" >/dev/null 2>&1; }
adopt() {
  [ "$1" = "$image" ] || "$here/docker-tag.sh" "$1" "$image"
  echo "==> $image: reused $2, not built"
}
# claim <id> [<digest>]: the image a job took by id or digest becomes the
# run's, and the run's next job on this daemon finds it by the digest. Exit 3:
# the run already uses another image than the one of the digest.
claim() {
  if [ -n "$runtag" ]; then
    "$here/ci-image-once.sh" record "$image" "$@"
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

# The turn. Its names are formed as those of ci-image-once.sh, whose empty
# image it uses.
repo=${GITHUB_REPOSITORY:-local}
prefix=${CI_STACK_PREFIX:-${repo##*/}-ci-}
lock="${prefix}turn-$(printf '%s' "$shared" | sha256sum | cut -c1-16)"
empty="${prefix}image-lock:base"
beat=${IMAGE_LOCK_BEAT:-30}
stale=${IMAGE_LOCK_STALE:-300}
# The id of the lock container while this job has the turn.
turn=
keeper=

# dk <docker arguments>: a daemon that does not answer costs a bounded time.
dk() { timeout -k 5 "${IMAGE_LOCK_CMD_TIMEOUT:-30}" docker "$@" 2>/dev/null; }
mark() { dk create --pull never --name "$1" "$empty" true; }

# quiet <id>...: every one of these containers is older than the stale time.
# When one cannot be read, nothing is known and the answer is no.
quiet() {
  local all at now
  all=$(dk inspect -f '{{.Created}}' "$@") && [ -n "$all" ] || return 1
  now=$(date +%s)
  while read -r at; do
    at=$(date -d "$at" +%s 2>/dev/null) || return 1
    [ $((now - at)) -ge "$stale" ] || return 1
  done <<< "$all"
}

# The lock only saves work: when the daemon gives none, or no turn comes
# inside the bound, the job goes on alone.
take_turn() {
  local began=$SECONDS missed=0 seen held name id
  # A GitHub-hosted runner's daemon is the job's own.
  [ "${RUNNER_ENVIRONMENT:-}" != github-hosted ] || return 0
  # --look took the turn and its background process still has it.
  [ ! -p "${IMAGE_TURN_FILE:-}" ] || return 0
  dk image inspect "$empty" >/dev/null \
    || head -c 1024 /dev/zero | dk import - "$empty" >/dev/null || missed=3
  while [ "$missed" -lt 3 ]; do
    if turn=$(mark "$lock") && [ -n "$turn" ]; then return 0; fi
    turn=
    held=
    seen=()
    while read -r name id; do
      [ -n "$id" ] || continue
      seen+=("$id")
      [ "$name" != "$lock" ] || held=$id
    done <<< "$(dk ps -a --no-trunc --filter "name=^$lock" --format '{{.Names}} {{.ID}}')"
    if [ -z "$held" ]; then
      # Given back a moment ago, or the daemon answers no container call.
      missed=$((missed + 1))
    else
      missed=0
      if quiet "${seen[@]}" && dk rm "$held" >/dev/null; then
        echo "==> $image: removed the lock $lock, whose holder gave no sign for ${stale}s"
        continue
      fi
    fi
    [ $((SECONDS - began)) -lt "${IMAGE_LOCK_WAIT:-900}" ] || break
    sleep "${IMAGE_LOCK_POLL:-2}"
  done
  echo "warn  $image: no turn at $lock; going on without it"
}

# keep_turn [<pid>]: give signs of life until file 8 says the turn ends, the
# process is gone or the bound is reached; then give the turn back. A lock
# another job removed as stale is not this job's, and neither are the beats.
keep_turn() {
  local end=$((SECONDS + ${IMAGE_TURN_MAX:-1800})) n=0 left
  set +e
  trap '' HUP
  while left=$((end - SECONDS)) && [ "$left" -gt 0 ]; do
    [ -z "${1:-}" ] || kill -0 "$1" 2>/dev/null || break
    [ "$left" -lt "$beat" ] || left=$beat
    ! read -r -t "$left" -u 8 _ || break
    dk rm "$lock-beat$n"
    mark "$lock-beat$n"
    n=$((1 - n))
  done
  # The beats go only after this turn's own lock did: once another job took
  # the turn, the beats of that name are its own.
  dk rm "$turn" && dk rm "$lock-beat0" "$lock-beat1"
}

# The turn lasts as long as this script: when it is killed, the background
# process sees that and gives the turn back.
hold_turn() {
  take_turn
  [ -n "$turn" ] || return 0
  exec 8<> <(:)
  keep_turn "$$" </dev/null >/dev/null 2>&1 &
  keeper=$!
}
end_turn() {
  # <> does not block when the process that has the turn is gone.
  if [ -p "${IMAGE_TURN_FILE:-}" ]; then
    echo end 1<>"$IMAGE_TURN_FILE" || true
  fi
  if [ -n "$keeper" ]; then
    echo end >&8 || true
    wait "$keeper" || true
  fi
}
# The turn outlasts this script. The runner ends the background process with
# the job, and the lock is stale after that.
leave_turn() {
  [ -n "$turn" ] || return 0
  if [ -z "${IMAGE_TURN_FILE:-}" ] || ! rm -f "${IMAGE_TURN_FILE:?}" || ! mkfifo "$IMAGE_TURN_FILE"; then
    dk rm "$turn" >/dev/null || true
    return 0
  fi
  exec 8<>"$IMAGE_TURN_FILE"
  { keep_turn; rm -f "${IMAGE_TURN_FILE:?}"; } </dev/null >/dev/null 2>&1 &
}

if [ -n "$look" ]; then
  ! have "$IMAGE_ID" || exit 0
  take_turn
  # The job whose turn it was may have loaded it.
  if have "$IMAGE_ID"; then
    [ -z "$turn" ] || dk rm "$turn" >/dev/null || true
    exit 0
  fi
  leave_turn
  exit 1
fi

taken=
finish() {
  local rc=$?
  end_turn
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
    hold_turn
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
    hold_turn
    digest=${IMAGE_REF##*@}
    # Any job can leave any image under any tag, so a tag on the daemon does
    # not say whose image it names. ci-image-once.sh answers from this run's
    # record of this digest, but that record is on the daemon too, where any
    # job can write one. So only a pull request job takes the image by it; a
    # main or merge queue job, or one that names no class, pulls by digest.
    if [ "${CI_CACHE_CLASS:-}" = pr ] && [ -n "$runtag" ] \
      && "$here/ci-image-once.sh" built "$image" "$digest" \
      && taken=$(id_of "$shared-$run"); then
      echo "==> $image: reused main's build $IMAGE_REF from the daemon, not built"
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
    kept=0
    claim "$taken" "$digest" || kept=$?
    docker image rm "$own" >/dev/null 2>&1 || true   # untags only: a claimed image stays
    # Two images in one run would make its jobs disagree on what they tested.
    [ "$kept" != 3 ] || refuse "this run already uses another image than main's build $IMAGE_REF"
    [ "$kept" = 0 ] || refuse "main's build $IMAGE_REF could not be kept on the daemon"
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
