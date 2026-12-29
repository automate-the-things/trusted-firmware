#!/usr/bin/env bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Build the pinned OP-TEE stack (make optee-tools, optee-qemu) cold into a
# runner directory, in the optee image, for CI to cache under
# `make -s optee-stack-key`: ci.yml's optee-stack job on a miss, and
# optee-stack.yml on main, whose save every pull request and merge queue run
# can restore. One container builds into the cache directory, which
# IN_IMAGE_CACHE_SAVE copies back out (scripts/in-toolchain-image.sh) unless
# OPTEE_STACK_SAVE=0 (the stack was restored); the network is for the fetch.
# With a second argument (#1594) the container also writes `make
# optee-qemu-pack`'s tar, this tree's TAs over the stack, to that file, which
# the optee legs unpack instead of each running optee-qemu.
set -euo pipefail

dir=${1:-} pack=${2:-}
if [ -z "$dir" ]; then
  echo "usage: $0 <runner cache directory> [<pack file>]" >&2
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
c=/var/cache/tfw-optee
cmd="make optee-tools OPTEE_CACHE=$c && make optee-qemu OPTEE_CACHE=$c"
export IN_IMAGE_NETWORK=bridge IN_IMAGE_CACHE="$dir:$c" IN_IMAGE_CACHE_SAVE="${OPTEE_STACK_SAVE:-1}"
if [ -z "$pack" ]; then
  exec "$(dirname "$0")/in-toolchain-image.sh" "$image" "$cmd"
fi
# The build's output goes to stderr: stdout carries the tar alone.
"$(dirname "$0")/in-toolchain-image.sh" "$image" \
  "{ $cmd; } >&2 && make -s --no-print-directory optee-qemu-pack OPTEE_CACHE=$c" >"$pack"
