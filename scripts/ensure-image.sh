#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Put a content-tagged devcontainer image on the Docker daemon, building it only when no copy of it exists.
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
family=${target#docker-build-}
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
  echo "==> $image: not on the daemon or the registry, building"
else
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
