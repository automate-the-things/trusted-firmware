#!/usr/bin/env bash
# Remove this repo's stopped CI leftovers on the runner host.
# Bounded: every docker call runs under REAP_CMD_TIMEOUT seconds (default 30),
# nothing new starts once REAP_BUDGET seconds (default 300) have passed, and
# anything that cannot be inspected in time is kept. It always exits 0.
#
# v7 (ci-template v1.91.1): a stale image lock that `docker rm` could not
# remove was tried again without a pause, so REAP_LOCK_WAIT's 60 rounds ended
# in 21 seconds, and docker's reason was never shown. A failed removal now
# waits a second like any other round, and its reason is printed once.
#
# v8 (ci-template v1.91.2): the runs' own image tags too, <image>-r<run
# id>-<attempt> (ci-image-once.sh v3), of the toolchain image
# (<repository>-toolchain) and of the integration image. Such a tag goes when
# it is REAP_IMAGE_MIN_AGE old and no container carries the label
# ci.run-image=<tag>: the run's record and its jobs' marks carry it, and are
# removed by age like every other container named <prefix>... (below).
# CUSTOMIZE (trusted-firmware): of the esp32 and the optee image as well
# (<repository>-esp32, <repository>-optee), which its jobs name the same way.
#
# v9 (ci-template v1.93.1): the run tags under a registry name too,
# <registry>/<owner>/<image>-r<run id>-<attempt>, for a job that builds under
# IMAGE_REGISTRY. Under a registry name only run tags go.
set -u

prefix=${1:-}
min_age=${2:-11100}
case $prefix in
  '' | *[!A-Za-z0-9_.-]*) echo "usage: $0 <prefix [A-Za-z0-9_.-]> [min-age-seconds]" >&2; exit 2 ;;
esac
case $min_age in
  '' | *[!0-9]*) echo "min-age-seconds must be a number: $min_age" >&2; exit 2 ;;
esac
image_min_age=${REAP_IMAGE_MIN_AGE:-7200}
case $image_min_age in
  '' | *[!0-9]*) echo "REAP_IMAGE_MIN_AGE must be a number: $image_min_age" >&2; exit 2 ;;
esac

lock_wait=${REAP_LOCK_WAIT:-60}
case $lock_wait in
  '' | *[!0-9]*) echo "REAP_LOCK_WAIT must be a number: $lock_wait" >&2; exit 2 ;;
esac

cmd_timeout=${REAP_CMD_TIMEOUT:-30}
case $cmd_timeout in
  '' | 0 | *[!0-9]*) echo "REAP_CMD_TIMEOUT must be a positive number: $cmd_timeout" >&2; exit 2 ;;
esac
budget=${REAP_BUDGET:-300}
case $budget in
  '' | *[!0-9]*) echo "REAP_BUDGET must be a number: $budget" >&2; exit 2 ;;
esac

now=$(date +%s)

# dk <args...>: docker under the per-call bound; a call that does not answer
# in time fails like any other failed call.
dk() { timeout -k 5 "$cmd_timeout" docker "$@"; }

# in_budget: 0 while REAP_BUDGET lasts; else a warning, once, and 1.
budget_spent=0
in_budget() {
  [ "$SECONDS" -lt "$budget" ] && return 0
  if [ "$budget_spent" = 0 ]; then
    echo "::warning::reaper: the ${budget}s budget is spent; what is left goes on the next job's reap"
    budget_spent=1
  fi
  return 1
}

# run <command...>: the command, or only its echo under REAP_DRY_RUN=1.
run() {
  if [ "${REAP_DRY_RUN:-0}" = 1 ]; then echo "dry   $*"; else timeout -k 5 "$cmd_timeout" "$@" >/dev/null; fi
}

# stale <container>: 0 when the container is stale (as above), 1 otherwise.
stale() {
  local out state finished created t
  if ! out=$(dk inspect -f '{{.State.Status}} {{.State.FinishedAt}} {{.Created}}' "$1" 2>/dev/null); then
    echo "warn  container $1 kept (inspect failed or did not answer within ${cmd_timeout}s)"
    return 1
  fi
  read -r state finished created <<<"$out" || return 1
  case $state in
    exited | dead) t=$finished ;;
    created) t=$created ;;
    *) return 1 ;;
  esac
  t=$(date -d "$t" +%s 2>/dev/null) || return 1
  [ $((now - t)) -ge "$min_age" ]
}

# image_lock: take the daemon's image lock (v5, above), waiting up to
# REAP_LOCK_WAIT seconds; 1 when it is not taken. image_unlock drops it.
lock="${prefix}image-lock"
lock_id=
image_lock() {
  local base="$lock:base" held at t i err said=
  for ((i = 0; i < lock_wait; i++)); do
    in_budget || return 1
    dk image inspect "$base" >/dev/null 2>&1 ||
      head -c 1024 /dev/zero | dk import - "$base" >/dev/null 2>&1
    lock_id=$(dk create --pull never --name "$lock" "$base" true 2>/dev/null) && return 0
    lock_id=
    if read -r held at < <(dk inspect -f '{{.Id}} {{.Created}}' "$lock" 2>/dev/null) &&
      t=$(date -d "$at" +%s 2>/dev/null) && [ $(($(date +%s) - t)) -ge 600 ]; then
      # v7: only a removal that worked goes round at once; a failed one says
      # why, once, and waits like any other round.
      if err=$(dk rm "$held" 2>&1 >/dev/null); then
        echo "lock  removed the stale $lock (created $at)"
        continue
      fi
      [ -n "$said" ] || echo "warn  the stale $lock (created $at) could not be removed: $err"
      said=1
    fi
    sleep 1
  done
  return 1
}
image_unlock() {
  [ -z "$lock_id" ] || dk rm "$lock_id" >/dev/null 2>&1
  lock_id=
}
trap image_unlock EXIT

reaped=0

# Compose projects.
for project in $(dk ps -a --filter label=com.docker.compose.project \
    --format '{{.Label "com.docker.compose.project"}}' | sort -u); do
  case $project in "$prefix"*) ;; *) continue ;; esac
  in_budget || break
  if ! ids=$(dk ps -aq --filter "label=com.docker.compose.project=$project"); then
    echo "keep  $project (its containers could not be listed)"
    continue
  fi
  keep=0
  for id in $ids; do
    if ! in_budget || ! stale "$id"; then keep=1; break; fi
  done
  if [ "$keep" = 1 ]; then
    echo "keep  $project (a container is live or stopped within ${min_age}s)"
    continue
  fi
  # shellcheck disable=SC2086 # one id per word
  set -- $ids
  echo "reap  $project: $# container(s)"
  run docker rm -v "$@" || echo "warn  $project: container removal failed"
  for net in $(dk network ls -q --filter "label=com.docker.compose.project=$project"); do
    run docker network rm "$net" || echo "warn  $project: network $net not removed"
  done
  for vol in $(dk volume ls -q --filter "label=com.docker.compose.project=$project"); do
    run docker volume rm "$vol" || echo "warn  $project: volume $vol not removed"
  done
  reaped=$((reaped + 1))
done

# Containers outside compose.
while read -r id name project; do
  [ -z "$project" ] || continue
  case $name in "$prefix"*) ;; *) continue ;; esac
  in_budget || break
  if stale "$id"; then
    echo "reap  container $name"
    run docker rm -v "$id" || echo "warn  container $name not removed"
  fi
done < <(dk ps -a --filter "name=^$prefix" \
  --format '{{.ID}} {{.Names}} {{.Label "com.docker.compose.project"}}')

# Content-addressed integration images (v2, above) and the runs' own tags (v8),
# under the image lock (v5).
images=0
repo=
if [ -n "${GITHUB_REPOSITORY:-}" ]; then
  repo="${GITHUB_REPOSITORY##*/}"
else
  case $prefix in ?*-ci-) repo="${prefix%-ci-}" ;; esac
fi
# is_run_tag <ref>: a name ci-image-once.sh gave one run, <image>-r<run>-<attempt>.
is_run_tag() { [[ $1 =~ -r[0-9]+-[0-9]+$ ]]; }
refs=
if [ "${REAP_DRY_RUN:-0}" = 1 ] || image_lock; then
  refs=$(dk images --filter "reference=${prefix}it" --filter "reference=*/*/${prefix}it" --format '{{.Repository}}:{{.Tag}}')
  for family in ${repo:+toolchain esp32 optee}; do
    in_budget || break
    refs+=" $(dk images --filter "reference=$repo-$family" --filter "reference=*/*/$repo-$family" --format '{{.Repository}}:{{.Tag}}')"
  done
else
  echo "keep  every ${prefix}it image (the image lock was not free within ${lock_wait}s)"
fi
for ref in $refs; do
  name=${ref%:*}
  case $name in
    "${prefix}it") ;;
    # Under a registry name only the run tags are this script's.
    */"${prefix}it") is_run_tag "$ref" || continue ;;
    # The shared tag of these images is not this script's. Without a repository
    # name no family was listed, and the pattern matches nothing.
    "${repo:-/}-toolchain" | "${repo:-/}-esp32" | "${repo:-/}-optee" | \
      */"${repo:-/}-toolchain" | */"${repo:-/}-esp32" | */"${repo:-/}-optee") is_run_tag "$ref" || continue ;;
    *) continue ;;
  esac
  in_budget || break
  id='' created=''
  read -r id created < <(dk image inspect -f '{{.Id}} {{.Created}}' "$ref" 2>/dev/null)
  if [ -z "$id" ] || [ -z "$created" ]; then
    echo "keep  image $ref (docker image inspect gave no id)"
    continue
  fi
  t=$(date -d "$created" +%s 2>/dev/null) || continue
  # Go prints the tag time as "2026-10-21 00:35:47.26 +0000 UTC"; date -d
  # takes it without the fraction and the zone name. A never-tagged image
  # reports the zero time, a large negative number.
  # An image whose tag time cannot be read is kept: its age is not known.
  # v6: so is one whose inspect succeeds but prints nothing (`date -d ""` is
  # today's midnight, which would age it from then).
  if ! tagged=$(dk image inspect -f '{{.Metadata.LastTagTime}}' "$ref" 2>/dev/null) || [ -z "$tagged" ]; then
    echo "keep  image $ref (its tag time could not be read)"
    continue
  fi
  tagged=$(sed -E 's/\.[0-9]+//; s/ [A-Z]+$//' <<<"$tagged")
  tagged=$(date -d "$tagged" +%s 2>/dev/null) || tagged=
  case $tagged in ''|*[!0-9]*) ;; *) [ "$tagged" -le "$t" ] || t=$tagged ;; esac
  if [ $((now - t)) -lt "$image_min_age" ]; then
    echo "keep  image $ref (created or tagged within ${image_min_age}s)"
    continue
  fi
  # v8: a run's own tag. Several runs' tags may name one id, so the id's
  # containers say nothing about this one; the label on the run's record, its
  # jobs' marks and its leases does. A job may ask for the tag while it goes:
  # then its label is there afterwards, and the tag is set again.
  if is_run_tag "$ref"; then
    if ! users=$(dk ps -a -q --filter "label=ci.run-image=$ref" 2>/dev/null); then
      echo "keep  image $ref (could not list its run's containers)"
    elif [ -n "$users" ]; then
      echo "keep  image $ref (in use: $(echo "$users" | wc -l) container(s) of its run)"
    else
      echo "reap  image $ref"
      if ! run docker image rm "$ref"; then
        echo "warn  image $ref not removed (in use?)"
      elif [ "${REAP_DRY_RUN:-0}" != 1 ] && [ -n "$(dk ps -a -q --filter "label=ci.run-image=$ref" 2>/dev/null)" ]; then
        dk tag "$id" "$ref" && echo "keep  image $ref (its run asked for it meanwhile)"
      else
        images=$((images + 1))
      fi
    fi
    continue
  fi
  # v4: a container on the id (a lease or a stack) keeps every tag of it.
  if ! users=$(dk ps -a -q --filter "ancestor=$id" 2>/dev/null); then
    echo "keep  image $ref (could not list the containers on $id)"
    continue
  fi
  if [ -n "$users" ]; then
    echo "keep  image $ref (in use: $(echo "$users" | wc -l) container(s) on $id)"
    continue
  fi
  echo "reap  image $ref"
  if run docker image rm "$ref"; then images=$((images + 1)); else echo "warn  image $ref not removed (in use?)"; fi
done
image_unlock

if [ "${REAP_DRY_RUN:-0}" = 1 ]; then done_as="would be removed"; else done_as=removed; fi
echo "reaper: $reaped compose project(s) and $images image(s) $done_as for prefix '$prefix'"
exit 0
