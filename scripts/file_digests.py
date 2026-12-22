#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Print "SHA256  PATH" for each file objcopy reads through its command words.

mk/firmware.mk's FILE_DIGESTS (the HEX stamp and the v3 tag-id's tools text,
review #1659 rounds 12 and 13): the words are read as objcopy reads its
command line, and a file is digested only where an option reads one
(review #1659 round 14): --add-section and --update-section NAME=FILE (FILE
after the first "=", as objcopy splits it, so a FILE holding "=" is that
file), --add-gnu-debuglink and the symbol-list options (--strip-symbols=FILE
and its kin), each as --opt=VALUE or --opt VALUE, a long option abbreviated
as getopt_long takes it. A word that is no option (the program, a launcher,
an operand), an option that writes a file (--dump-section) or one that takes
no file is never digested, so an executable, an output or a word that only
happens to name a file is no input. An @FILE's contents are further words,
split as binutils splits them (libiberty's buildargv, review #1659 round
13): white space separates words outside quotes, a single or double quote
groups up to its partner, and a backslash takes the next character
literally, inside quotes too. Their own @FILEs are read likewise, eight deep
at most; an @FILE that names no file stays a word, as libiberty leaves it.
A file an option names that cannot be read fails the run, as objcopy would.
"""

import hashlib
import os
import sys

MAX_DEPTH = 8

# objcopy's options whose argument is NAME=FILE, FILE read (objcopy.c).
SECTION_FILE_OPTS = ("add-section", "update-section")
# objcopy's options whose argument is a file it reads.
FILE_OPTS = ("add-gnu-debuglink", "strip-symbols", "strip-unneeded-symbols",
             "keep-symbols", "localize-symbols", "globalize-symbols",
             "keep-global-symbols", "weaken-symbols", "redefine-syms")
# objcopy's own options that are a prefix of one above and read no file:
# getopt_long takes an exact name before an abbreviation.
EXACT_OTHER_OPTS = ("strip-symbol", "strip-unneeded-symbol", "strip-unneeded",
                    "keep-symbol", "localize-symbol", "globalize-symbol",
                    "keep-global-symbol", "weaken-symbol", "weaken",
                    "redefine-sym")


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


def _digest(path, out):
    with open(path, "rb") as f:
        data = f.read()
    out.append((hashlib.sha256(data).hexdigest(), path))
    return data


def expand(words, out, depth=0):
    """The words with each @FILE replaced by its words, as libiberty's
    expandargv does, each response file's digest appended to out."""
    if depth >= MAX_DEPTH:
        raise ValueError("response files nested deeper than %d" % MAX_DEPTH)
    flat = []
    for w in words:
        if w.startswith("@") and os.path.isfile(w[1:]):
            data = _digest(w[1:], out)
            flat += expand(buildargv(data.decode("utf-8", "surrogateescape")), out, depth + 1)
        else:
            flat.append(w)
    return flat


def _option(name):
    """The option a long option name selects: SECTION_FILE_OPTS' or
    FILE_OPTS' entry, or None for one that reads no file."""
    if name in EXACT_OTHER_OPTS:
        return None
    opts = SECTION_FILE_OPTS + FILE_OPTS
    if name in opts:
        return name
    for opt in opts:
        if name and opt.startswith(name):
            return opt
    return None


def digests(words, out=None):
    """The (digest, path) of each response file and each file an objcopy
    option among the words reads, in the order objcopy meets them."""
    out = [] if out is None else out
    flat = expand(words, out)
    i = 0
    while i < len(flat):
        w = flat[i]
        i += 1
        if w == "--":
            break
        if not w.startswith("--"):
            continue
        name, eq, value = w[2:].partition("=")
        opt = _option(name)
        if opt is None:
            continue
        if not eq:
            if i >= len(flat):
                raise ValueError("--%s names no file" % opt)
            value = flat[i]
            i += 1
        if opt in SECTION_FILE_OPTS:
            sec, eq, value = value.partition("=")
            if not eq:
                raise ValueError("--%s %s names no file (NAME=FILE)" % (opt, sec))
        if not value:
            raise ValueError("--%s names no file" % opt)
        _digest(value, out)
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
