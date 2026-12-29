#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Whether a TF-M build defined MACRO where it is used (row #608 slice 9;
# scripts/tfm-flash-layout.sh, make tfm-layout and tfm-flash).
#
# scripts/tfm-build-sets-ob.py BUILD MACRO
# scripts/tfm-build-sets-ob.py --none BUILD MACRO...
# scripts/tfm-build-sets-ob.py --all BUILD MACRO...
#
# Prints 1 or 0. The answer is the build's own: BUILD/compile_commands.json
# (scripts/tfm-build.sh configures with CMAKE_EXPORT_COMPILE_COMMANDS=ON) holds
# the compile command of every file the build compiled; each file in it whose
# source names MACRO is preprocessed again with that very command (its
# compiler, defines, include paths and forced includes; -E -dM in place of its
# output and dependency options), and the answer is 1 when MACRO is defined in
# any of them. Where the build left no record, or none of a file that names
# MACRO, the configuration is unknown and the answer is 1, never 0: the caller
# refuses a 1. A command this cannot read again, or one that fails, stops here.
#
# --none prints nothing and fails, naming each MACRO whose answer is 1: the
# build's own check of a BL2 that programs no option byte (scripts/tfm-build.sh).
#
# --all prints 1 when each MACRO is defined in every recorded file that names
# it, and 0 otherwise: make tfm-layout's BL2_PROTECTED. There 1 is the answer
# that reassures, so an unknown configuration prints 0.
import json
import re
import shlex
import subprocess
import sys
from pathlib import Path

# Options that name an output or a dependency file, with the argument that follows them.
WITH_ARG = {"-o", "-MF", "-MT", "-MQ"}
DROP = {"-c", "-MD", "-MMD", "-MP", "-E", "-S"}


def die(msg):
    print(f"tfm-build-sets-ob: {msg}", file=sys.stderr)
    sys.exit(1)


class Unknown(Exception):
    """The build left no record that answers for the macro."""


def unknown(why, answered):
    print(f"tfm-build-sets-ob: {why}: the configuration is unknown, answered {answered}", file=sys.stderr)
    return answered


def args_of(entry):
    if "arguments" in entry:
        return list(entry["arguments"])
    if "command" in entry:
        return shlex.split(entry["command"])
    die(f"an entry for {entry.get('file')} has neither arguments nor command")
    return []


def preprocess(entry, src):
    args = args_of(entry)
    if not args:
        die(f"an empty compile command for {src}")
    out = [args[0]]
    skip = False
    for a in args[1:]:
        if skip:
            skip = False
            continue
        if a in WITH_ARG:
            skip = True
            continue
        if a in DROP or (a.startswith("-o") and len(a) > 2) or a.startswith(("-MF", "-MT", "-MQ")):
            continue
        if a.startswith("@"):
            die(f"the compile command of {src} reads a response file ({a}): not read again here")
        out.append(a)
    out += ["-E", "-dM"]
    r = subprocess.run(out, cwd=entry.get("directory") or ".", capture_output=True, text=True, check=False)
    if r.returncode != 0:
        die(f"preprocessing {src} with its compile command failed: {r.stderr.strip()[-400:]}")
    return r.stdout


def uses(build, macro):
    """For each recorded file that names macro, whether it was compiled with it defined."""
    if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", macro):
        die(f"'{macro}' is not a macro name")
    db = build / "compile_commands.json"
    if not db.is_file():
        raise Unknown(f"no {db} (the build did not record its compile commands)")
    try:
        entries = json.loads(db.read_text())
    except (OSError, ValueError) as e:
        die(f"cannot read {db}: {e}")
    word = re.compile(rf"\b{macro}\b")
    defined = re.compile(rf"^#define {macro}(\s|$)", re.M)
    named = False
    for entry in entries:
        src = Path(entry.get("directory") or ".") / entry.get("file", "")
        try:
            text = src.read_text(errors="replace")
        except OSError:
            continue
        if not word.search(text):
            continue
        named = True
        yield bool(defined.search(preprocess(entry, src)))
    if not named:
        raise Unknown(f"no file in {db} names {macro}")


def answer(build, macro):
    """1 when a file was compiled with macro defined, or when that is unknown."""
    try:
        return int(any(uses(build, macro)))
    except Unknown as e:
        return unknown(e, 1)


def all_defined(build, macros):
    """1 when every file that names one of macros was compiled with it defined, 0 when not or unknown."""
    try:
        return int(all(all(uses(build, macro)) for macro in macros))
    except Unknown as e:
        return unknown(e, 0)


def main():
    args = sys.argv[1:]
    mode = args.pop(0) if args[:1] in (["--none"], ["--all"]) else ""
    if len(args) < 2 or (len(args) > 2 and not mode):
        die("usage: tfm-build-sets-ob.py BUILD MACRO, or --none BUILD MACRO..., or --all BUILD MACRO...")
    build, macros = Path(args[0]), args[1:]
    if mode == "--all":
        print(all_defined(build, macros))
        return
    if not mode:
        print(answer(build, macros[0]))
        return
    still = [macro for macro in macros if answer(build, macro)]
    if still:
        die(f"{build} does not show a build without {', '.join(still)}")


if __name__ == "__main__":
    main()
