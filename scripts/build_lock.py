#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Run a command while holding an exclusive lock on a file (#1555, review
# #1645 item 3): ALIAS_UCCS_V3=1's `make firmware` and `make coswid-ref` run
# their build under the lock of the image's directory, so one directory has
# one build at a time, from the generated header to the published HEX and its
# reference. The lock is taken (waiting for any holder), its descriptor is made
# inheritable and the command replaces this process, so the lock is held until
# the command and every process it leaves holding the descriptor exits; the
# command keeps every descriptor it was given (a make jobserver's included).
#
#   build_lock.py LOCKFILE COMMAND [ARG...]

import fcntl
import os
import sys


def main(argv):
    if len(argv) < 2:
        sys.stderr.write("usage: build_lock.py LOCKFILE COMMAND [ARG...]\n")
        return 2
    path, cmd = argv[0], argv[1:]
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    fd = os.open(path, os.O_RDWR | os.O_CREAT, 0o644)
    fcntl.flock(fd, fcntl.LOCK_EX)
    os.set_inheritable(fd, True)
    try:
        os.execvp(cmd[0], cmd)
    except OSError as e:
        sys.stderr.write(f"build_lock.py: {cmd[0]}: {e.strerror}\n")
        return 127


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
