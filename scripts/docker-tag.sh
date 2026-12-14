#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Tag <source> as <target>, where <target> is a content-addressed devcontainer image name (mk/docker.mk).
set -euo pipefail

docker=${DOCKER:-docker}
src=${1:-}
dst=${2:-}
if [ -z "$src" ] || [ -z "$dst" ]; then
  echo "usage: $0 <source> <target>" >&2
  exit 2
fi

if err=$("$docker" tag "$src" "$dst" 2>&1); then
  exit 0
fi
case "$err" in
*AlreadyExists* | *"already exists"*) ;;
*)
  echo "$err" >&2
  exit 1
  ;;
esac

id() { "$docker" image inspect --format '{{.Id}}' "$1" 2>/dev/null; }
want=$(id "$src") || want=
have=$(id "$dst") || have=
# Main run 46440088341: the daemon said the name "already exists, but accessing it also failed", and the
# name read as no image. Wait and read it again; a name that reads is checked below. While it still reads
# as no image, tag again: docker tag re-points an existing name, so this script never removes the target,
# and an image another leg publishes meanwhile is never deleted.
attempt=0
while [ -z "$have" ] && [ "$attempt" -lt 5 ]; do
  attempt=$((attempt + 1))
  sleep "${DOCKER_TAG_RETRY_SLEEP:-2}"
  have=$(id "$dst") || have=
  [ -z "$have" ] || break
  if err=$("$docker" tag "$src" "$dst" 2>&1); then
    echo "==> $dst: the name read as no image after a lost tag race; tagged again (attempt $attempt)"
    exit 0
  fi
  have=$(id "$dst") || have=
done
if [ -n "$want" ] && [ "$want" = "$have" ]; then
  echo "==> $dst: another leg tagged the same image ($want) first; kept"
  exit 0
fi
label() {
  local v
  v=$("$docker" image inspect --format '{{index .Config.Labels "tfw.image.inputs"}}' "$1" 2>/dev/null) || v=
  [ "$v" = "<no value>" ] || echo "$v"
}
want_label=$(label "$src")
have_label=$(label "$dst")
if [ -n "$want_label" ] && [ "$want_label" = "$have_label" ]; then
  echo "==> $dst: another leg tagged an image of the same inputs ($want_label) first; kept"
  exit 0
fi
echo "$err" >&2
echo "docker-tag: $dst resolves to '${have:-nothing}' labelled '${have_label:-nothing}', not $src's '${want:-nothing}' labelled '${want_label:-nothing}'" >&2
exit 1
