#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Print "SHA256  PATH" for each file a tool's command words name.

mk/firmware.mk's FILE_DIGESTS (the HEX stamp and the v3 tag-id's tools text,
review #1659 rounds 12 and 13): a word names a file as itself, after a
leading "@", or after its first or its last "=" (--add-section NAME=FILE,
--update-section NAME=FILE, --strip-symbols=FILE). An @FILE's contents are
the tool's further words, split as binutils splits them (libiberty's
buildargv, review #1659 round 13): white space separates words outside
quotes, a single or double quote groups up to its partner, and a backslash
takes the next character literally, inside quotes too. Their own @FILEs are
read likewise, eight deep at most. A file that cannot be read fails the run.
"""

import hashlib
import os
import sys

MAX_DEPTH = 8


def buildargv(text):
    """The words libiberty's buildargv makes of a response file's text."""
    words = []
    i, n = 0, len(text)
    while i < n:
        while i < n and text[i].isspace():
            i += 1
        if i >= n:
            break
        arg = []
        squote = dquote = bsquote = False
        while i < n:
            c = text[i]
            if c.isspace() and not (squote or dquote or bsquote):
                break
            if bsquote:
                bsquote = False
                arg.append(c)
            elif c == "\\":
                bsquote = True
            elif squote:
                if c == "'":
                    squote = False
                else:
                    arg.append(c)
            elif dquote:
                if c == '"':
                    dquote = False
                else:
                    arg.append(c)
            elif c == "'":
                squote = True
            elif c == '"':
                dquote = True
            else:
                arg.append(c)
            i += 1
        words.append("".join(arg))
    return words


def _escape(path):
    return path.replace("\\", "\\\\").replace("\n", "\\n")


def digests(words, depth=0, out=None):
    """The (digest, path) of each file the words name, response files read."""
    if depth >= MAX_DEPTH:
        raise ValueError("response files nested deeper than %d" % MAX_DEPTH)
    out = [] if out is None else out
    for w in words:
        cands = [w, w[1:] if w.startswith("@") else w]
        if "=" in w:
            cands += [w.split("=", 1)[1], w.rsplit("=", 1)[1]]
        for c in cands:
            if not c or not os.path.isfile(c):
                continue
            with open(c, "rb") as f:
                data = f.read()
            out.append((hashlib.sha256(data).hexdigest(), c))
            if w.startswith("@") and c == w[1:]:
                digests(buildargv(data.decode("utf-8", "surrogateescape")), depth + 1, out)
    return out


def main(argv):
    try:
        found = digests(argv)
    except (OSError, ValueError) as e:
        print("file_digests: %s" % e, file=sys.stderr)
        return 1
    for d, p in found:
        print("%s  %s" % (d, _escape(p)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
