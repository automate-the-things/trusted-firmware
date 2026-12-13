#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Build the pinned OP-TEE stack (make optee-tools, optee-qemu) cold into a
# runner directory, in the optee image, for CI to cache under
# `make -s optee-stack-key`: ci.yml's optee-stack job on a miss, and
# optee-stack.yml on main, whose save every pull request and merge queue run
# can restore. One container builds into an empty cache directory, which
# IN_IMAGE_CACHE_SAVE copies back out (scripts/in-toolchain-image.sh); the
# network is for the fetch.
set -euo pipefail

dir=${1:-}
if [ -z "$dir" ]; then
  echo "usage: $0 <runner cache directory>" >&2
  exit 2
fi

# v1.29.4 and v1.29.5: Athens first when the runner sets DEVCACHE_GOPROXY and
# the cache answers, `|` so any error falls through to the public proxy; "$bp"
# is one quoted make argument and the Makefile quotes it.
bp=
if [ -n "${DEVCACHE_GOPROXY:-}" ] && curl -s -o /dev/null --max-time 5 "$DEVCACHE_GOPROXY/"; then
  bp="GO_BUILD_PROXY=$DEVCACHE_GOPROXY|https://proxy.golang.org"
fi
make docker-image-optee ${bp:+"$bp"}
image=$(make -s optee-image)

mkdir -p "$dir"
IN_IMAGE_NETWORK=bridge IN_IMAGE_CACHE="$dir:/var/cache/tfw-optee" IN_IMAGE_CACHE_SAVE=1 \
  "$(dirname "$0")/in-toolchain-image.sh" "$image" \
  "make optee-tools OPTEE_CACHE=/var/cache/tfw-optee && make optee-qemu OPTEE_CACHE=/var/cache/tfw-optee"
