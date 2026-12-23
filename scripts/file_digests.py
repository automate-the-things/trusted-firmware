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
as getopt_long takes it. The words up to objcopy's own name (a launcher, its
options and its "--") are the launcher's, and the argument of an option that
reads no file is that option's, whatever it looks like (review #1682). Where
the program is not objcopy by name (ccache, a wrapper script), its own words
cannot be told from objcopy's, so a file any of them could have objcopy read is
digested as well when it exists: one too many builds the HEX again, one passed
over would leave it stale (review #1705). A word
that is no option (the program, a launcher, an operand), an option that
writes a file (--dump-section) or one that takes no file is never digested,
so an executable, an output or a word that only happens to name a file is no
input. An @FILE's contents are further words,
split as binutils splits them (libiberty's buildargv, review #1659 round
13): white space separates words outside quotes, a single or double quote
groups up to its partner, and a backslash takes the next character
literally, inside quotes too. Their own @FILEs are read likewise, eight deep
at most; an @FILE that names no file stays a word, as libiberty leaves it.
A file an option names that cannot be read fails the run, as objcopy would.
"""

import hashlib
import os
import re
import sys

MAX_DEPTH = 8

# objcopy's options whose argument is NAME=FILE, FILE read (objcopy.c).
SECTION_FILE_OPTS = ("add-section", "update-section")
# objcopy's options whose argument is a file it reads.
FILE_OPTS = ("add-gnu-debuglink", "strip-symbols", "strip-unneeded-symbols",
             "keep-symbols", "localize-symbols", "globalize-symbols",
             "keep-global-symbols", "weaken-symbols", "redefine-syms")
# objcopy's other long options (objcopy.c's copy_options): those that want an
# argument, the next word when none is attached with "=", and those that take
# none or only an attached one.
ARG_OPTS = ("add-symbol", "adjust-section-vma", "adjust-start", "adjust-vma",
            "alt-machine-code", "binary-architecture", "byte",
            "change-addresses", "change-section-address", "change-section-lma",
            "change-section-vma", "change-start", "dump-section",
            "elf-stt-common", "file-alignment", "format", "gap-fill",
            "globalize-symbol", "heap", "image-base", "input-format",
            "input-target", "interleave-width", "keep-global-symbol",
            "keep-section", "keep-section-symbols", "keep-symbol",
            "localize-symbol",
            "long-section-names", "only-section", "output-format",
            "output-target", "pad-to", "plugin", "prefix-alloc-sections",
            "prefix-sections", "prefix-symbols", "redefine-sym",
            "remove-relocations", "remove-section", "rename-section",
            "reverse-bytes", "section-alignment", "set-section-alignment",
            "set-section-flags", "set-start", "srec-len", "stack",
            "strip-symbol", "strip-unneeded-symbol", "subsystem", "target",
            "verilog-data-width", "weaken-symbol")
NO_ARG_OPTS = ("adjust-warnings", "change-leading-char", "change-warnings",
               "compress-debug-sections", "debugging",
               "decompress-debug-sections", "disable-deterministic-archives",
               "discard-all", "discard-locals",
               "enable-deterministic-archives", "extract-dwo",
               "extract-symbol", "help", "impure", "info", "interleave",
               "keep-file-symbols", "localize-hidden",
               "merge-notes", "no-adjust-warnings", "no-change-warnings",
               "no-merge-notes", "only-keep-debug", "preserve-dates", "pure",
               "readonly-text", "remove-leading-char", "srec-forceS3",
               "strip-all", "strip-debug", "strip-dwo",
               "strip-section-headers", "strip-unneeded", "verbose", "version",
               "weaken", "wildcard", "writable-text")
# objcopy's short options that want an argument, the rest of the word or the
# next one.
SHORT_ARG_OPTS = "bdijsBFGIKLNORW"
# env's options that want an argument, as mk/firmware.mk's TOOL_DIGESTS
# follows them (it refuses -C and -S).
ENV_ARG_OPTS = ("--unset", "--argv0")
ENV_SHORT_ARG_OPTS = "ua"
# objcopy by name, bare, prefixed with its target or suffixed with its version.
OBJCOPY_NAME = re.compile(r"(.*-)?objcopy(-?[0-9.]+)?(\.exe)?")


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
    """The long option a name selects, exact or abbreviated as getopt_long
    takes it, or None. Of the options an abbreviation could be, one that
    reads a file comes first, so a file is never passed over in silence."""
    opts = SECTION_FILE_OPTS + FILE_OPTS + ARG_OPTS + NO_ARG_OPTS
    if name in opts:
        return name
    for opt in opts:
        if name and opt.startswith(name):
            return opt
    return None


def _wants_next(word, letters):
    """Whether a word of short options takes the next word as an argument:
    its first letter that wants one is its last."""
    for i, c in enumerate(word[1:], 2):
        if c in letters:
            return i == len(word)
    return False


def _is_objcopy(word):
    return "=" not in word and OBJCOPY_NAME.fullmatch(os.path.basename(word)) is not None


def env_command(words):
    """The command the words run: env's options, "--" and assignments are
    followed to the one it runs."""
    i, n = 0, len(words)
    while i < n and os.path.basename(words[i]) == "env":
        i += 1
        while i < n and words[i].startswith("-") and words[i] != "--":
            w = words[i]
            i += 1
            if w in ENV_ARG_OPTS or (not w.startswith("--")
                                     and _wants_next(w, ENV_SHORT_ARG_OPTS)):
                i += 1
        if i < n and words[i] == "--":
            i += 1
        while i < n and "=" in words[i]:
            i += 1
    return words[i:]


def after_program(words):
    """The words of a command that objcopy itself is given: those after its
    name. Behind a launcher the program is the first word named objcopy, and
    where none is, the command is a wrapper that passes its words on. A list
    that starts with an option or an @FILE names no program."""
    if not words or words[0][:1] in ("-", "@"):
        return words
    for j, w in enumerate(words):
        if _is_objcopy(w):
            return words[j + 1:]
    return words[1:]


def possible_inputs(words):
    """The (digest, path) of every response file and every existing file a
    word could have objcopy read, whatever comes before the word. This is for
    a command whose first word is not objcopy: a launcher's or a wrapper's own
    words cannot be told from the ones it hands to objcopy, and a later word
    named objcopy may be an option's argument."""
    out = []
    flat = expand(words, out)
    for i, w in enumerate(flat):
        name, eq, value = w[2:].partition("=")
        opt = _option(name) if w.startswith("--") else None
        if opt not in SECTION_FILE_OPTS + FILE_OPTS:
            continue
        if not eq:
            value = flat[i + 1] if i + 1 < len(flat) else ""
        if opt in SECTION_FILE_OPTS:
            value = value.partition("=")[2]
        if os.path.isfile(value):
            _digest(value, out)
    return out


def digests(words):
    """The (digest, path) of each response file and each file an objcopy
    option among the words reads, in the order objcopy meets them; then, where
    the command's program is not objcopy by name, the possible_inputs not
    among them."""
    command = env_command(words)
    out = _read_by_objcopy(after_program(command))
    if command and not _is_objcopy(command[0]) and command[0][:1] not in ("-", "@"):
        out += [d for d in dict.fromkeys(possible_inputs(command[1:])) if d not in out]
    return out


def _read_by_objcopy(words):
    """digests, of the words objcopy itself is given."""
    out = []
    flat = expand(words, out)
    i = 0
    while i < len(flat):
        w = flat[i]
        i += 1
        if w == "--":
            break
        if not w.startswith("--"):
            if w.startswith("-") and _wants_next(w, SHORT_ARG_OPTS):
                i += 1
            continue
        name, eq, value = w[2:].partition("=")
        opt = _option(name)
        if opt is None or opt in NO_ARG_OPTS:
            continue
        if opt in ARG_OPTS:
            i += 0 if eq else 1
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
