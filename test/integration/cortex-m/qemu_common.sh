# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
# shellcheck shell=sh
#
# Sourced by qemu_test.sh, qemu_wire_test.sh and qemu_tfm_wire_test.sh: the
# directory for the run's sockets, and the one QEMU that runs at a time. The
# caller sets pid to the QEMU it started; every exit stops it and removes the
# directory.

# The sockets in a short directory of their own: a Unix socket's path is
# limited to about a hundred bytes, which a CI checkout's build path can pass.
sockdir=$(mktemp -d)
pid=

# stop: end the QEMU at $pid, if one runs, and wait for it at most 10 s.
stop() {
    if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
        kill "$pid"
        timeout 10 tail --pid="$pid" -f /dev/null || true
    fi
    pid=
}
trap 'stop; rm -rf "${sockdir:?}"' EXIT
