#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Print the pty QEMU attached a guest's serial port to, read over QMP.

    qmp_pty.py <qmp socket> [<chardev label>] [<bound seconds>]

qemu_wire_test.sh starts QEMU with `-serial pty -qmp unix:<socket>,...` and
needs the /dev/pts path of serial0, which QEMU picks. QMP's query-chardev
names it as "pty:<path>" (QEMU's docs/interop/qmp-spec.rst and
qapi/char.json). The greeting, qmp_capabilities and query-chardev share one
deadline; a monitor that does not answer within it fails the run with what
was awaited, never a hang. Exit 1 and a reason on stderr on any failure.

qmp_regs.py imports the QMP client, monitor, from here.
"""

import contextlib
import json
import socket
import sys
import time


class Failed(Exception):
    pass


@contextlib.contextmanager
def monitor(path, deadline, bound):
    """Connect to the QMP monitor on the Unix socket at path and negotiate its
    capabilities. The value is execute(cmd, arguments=None), which returns a
    command's answer. Raise Failed on a failure, or once time.monotonic()
    passes deadline, bound seconds after the start."""
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    try:
        s.settimeout(bound)
        s.connect(path)
    except OSError as e:
        s.close()
        raise Failed(f"connecting to {path}: {e}")
    with s, s.makefile("rwb") as stream:

        def receive(what):
            # Every QMP message is one line of JSON; events may arrive between
            # a command and its answer and are passed over.
            while True:
                left = deadline - time.monotonic()
                if left <= 0:
                    raise Failed(f"no {what} within {bound:g} s")
                s.settimeout(left)
                try:
                    line = stream.readline()
                except OSError as e:
                    raise Failed(f"waiting for {what}: {e}")
                if not line:
                    raise Failed(f"QEMU closed the monitor before {what}")
                msg = json.loads(line)
                if "event" in msg:
                    continue
                if "error" in msg:
                    raise Failed(f"{what}: {msg['error'].get('desc', msg['error'])}")
                return msg

        def execute(cmd, arguments=None):
            req = {"execute": cmd}
            if arguments is not None:
                req["arguments"] = arguments
            stream.write(json.dumps(req).encode() + b"\n")
            stream.flush()
            return receive(f"the answer to {cmd}")["return"]

        if "QMP" not in receive("the QMP greeting"):
            raise Failed(f"{path} is not a QMP monitor")
        execute("qmp_capabilities")
        yield execute


def pty(path, label, bound):
    """The path of the pty behind the chardev label; raise Failed on a failure."""
    with monitor(path, time.monotonic() + bound, bound) as execute:
        for dev in execute("query-chardev"):
            if dev.get("label") == label:
                name = dev.get("filename", "")
                if not name.startswith("pty:"):
                    raise Failed(f"{label} is {name!r}, not a pty: start QEMU with -serial pty")
                return name[len("pty:"):]
    raise Failed(f"QEMU has no chardev {label}")


def main(argv):
    if not 2 <= len(argv) <= 4:
        print(__doc__.strip().splitlines()[2].strip(), file=sys.stderr)
        sys.exit(2)
    label = argv[2] if len(argv) > 2 else "serial0"
    bound = float(argv[3]) if len(argv) > 3 else 10.0
    try:
        print(pty(argv[1], label, bound))
    except Failed as e:
        print(f"qmp_pty: {e}", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main(sys.argv)
