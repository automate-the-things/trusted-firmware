#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""The reference CoSWID of one firmware image (#1555, the claims-layout ADR
decision 2): what the build shipped, for a Verifier to set against what the
device observed.

The device's version-3 claims set carries an evidence CoSWID (RFC 9393) whose
evidence (3) item lists one file-entry per layer, {hash (7): [1, sha-256],
fs-name (24): name}. This writes the matching reference tag for the image:
the same tag-id, software-name, entity, tag-version and software-version, and
a payload (6) item with one file-entry per layer under the same fs-names. The
Verifier finds the reference by tag-id and matches the file-entries by
fs-name. file is one-or-more<file-entry> (RFC 9393 section 2.9.2): one layer
is the bare entry, two or more an array, as the evidence sends them.

The tag-id is the image's: a name-based UUID (RFC 9562 version 5, URL
namespace) over the name mk/firmware.mk composes, which the build also bakes
into the firmware (--tag-id-for prints it, --c as a C byte list).

The bytes are deterministic CBOR (RFC 8949 section 4.2.1): the items in
src/caps/uccs_v3.c's order, every head in its shortest form.
"""
import argparse
import hashlib
import importlib.metadata
import importlib.util
import json
import os
import re
import shlex
import shutil
import stat
import subprocess
import sys
import tempfile
import uuid

SOFTWARE_NAME = "tfw"

# CoSWID map keys, RFC 9393 section 2.3.
CO_TAG_ID, CO_SOFTWARE_NAME, CO_ENTITY = 0, 1, 2
CO_PAYLOAD, CO_HASH, CO_TAG_VERSION, CO_SOFTWARE_VERSION = 6, 7, 12, 13
CO_FILE, CO_FS_NAME, CO_ENTITY_NAME, CO_ROLE = 17, 24, 31, 33
ROLE_TAG_CREATOR = 1
NI_SHA256 = 1  # IANA Named Information Hash Algorithm registry

# The ADR's layer fs-names, fixed in the go-xkms profile.
LAYERS = ("boot", "fw", "app", "s", "m7", "ta")

# What the firmware sends for a layer whose measurement is missing at run time
# (the application stopped, or one that supplies no evidence): the ADR's
# decision 2 keeps it apart from every reference digest, so a reference never
# carries it, or a Verifier would accept the absent layer.
MISSING = bytes(32)


def tag_id_for(name):
    """The image's 16-byte tag-id for the build's name."""
    return uuid.uuid5(uuid.NAMESPACE_URL, name).bytes


def read_inputs(path):
    """The files a make dependency list (the compiler's -MM -MG output) names
    as prerequisites, in order and each once: every source and every header
    the preprocessor read for it."""
    with open(path, encoding="utf-8") as f:
        text = f.read().replace("\\\n", " ")
    seen, out = set(), []
    for line in text.splitlines():
        _, colon, deps = line.partition(": ")
        if not colon:
            continue
        for tok in re.split(r"(?<!\\)\s+", deps.strip()):
            tok = tok.replace("\\ ", " ")
            if tok and tok not in seen:
                seen.add(tok)
                out.append(tok)
    return out


def input_key(path, roots=()):
    """The name a build input is digested under: relative to a named root
    (NAME/rel, the application's directory as app/), else to the checkout
    (the working directory), else its absolute path, so two checkouts of one
    tree in two directories name each file alike. Where roots nest (the
    image directory inside the checkout, a checkout inside the toolchain's
    root) the innermost names the file (review #1659), so no root's own
    install path decides which name a file gets."""
    p = os.path.abspath(path)
    best = None
    for name, root in list(roots) + [(None, os.getcwd())]:
        root = os.path.abspath(root)
        if os.path.dirname(root) == root:
            continue  # the file system's root names nothing: every path is under it
        if p.startswith(root + os.sep) and (best is None or len(root) > len(best[1])):
            best = (name, root)
    if best is None:
        return p
    rel = os.path.relpath(p, best[1])
    return rel if best[0] is None else best[0] + "/" + rel


_LD_OPENED = re.compile(r"^(?:attempt to open (.+) succeeded|opened script file (.+))$")


def read_link_trace(path, roots=(), skip_dirs=(), skip=()):
    """What a probe link of the image (the linker's --verbose output) shows
    contributes to it beyond the image's own objects: the linker's version
    line, the default linker script it prints when it uses an internal one,
    and every file it opened (crt objects, the toolchain's libraries and the
    ones -l or TFM_NS_LIBS name, every linker script, INCLUDE's too), in the
    order opened and each once. Returns (text, [(key, path)]): a file inside
    the checkout or a root is keyed as input_key names it, any other (the
    toolchain's) by its file name alone, so its bytes and not its install
    path are digested. Files under skip_dirs (the probe's own temporaries,
    LTO's partitions) and the paths in skip (the objects digested in link
    order) are left out."""
    with open(path, encoding="utf-8", errors="replace") as f:
        lines = f.read().splitlines()
    text, files, seen = [], [], set()
    skip = {os.path.abspath(p) for p in skip}
    skip_dirs = [os.path.abspath(d) + os.sep for d in skip_dirs]
    script = None
    for line in lines:
        if script is not None:
            if line.startswith("=========="):
                if script:
                    text.append("\n".join(script))
                    script = None
                else:
                    script = [""]
            elif script:
                script.append(line)
            continue
        if line.startswith("GNU ld"):
            text.append(line)
        elif line.startswith("using internal linker script"):
            script = []
            continue
        m = _LD_OPENED.match(line)
        if not m:
            continue
        p = os.path.abspath(m.group(1) or m.group(2))
        if p in skip or p in seen or any(p.startswith(d) for d in skip_dirs):
            continue
        seen.add(p)
        key = input_key(p, roots)
        if os.path.isabs(key):
            key = "toolchain/" + os.path.basename(p)
        files.append((key, p))
    if not files:
        raise ValueError(f"the link trace {path} names no file the link opened")
    return "\n".join(text), files


THIN_ARCHIVE_MAGIC = b"!<thin>\n"


def read_link_input(path):
    """The bytes of a file the link reads, refusing a thin archive (review
    #1645 round 4): its members are other files it names by path, so its own
    bytes are not what the link takes from it, and a changed member would
    not move the tag-id."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:len(THIN_ARCHIVE_MAGIC)] == THIN_ARCHIVE_MAGIC:
        raise ValueError(f"{path} is a thin archive, whose members the tag-id cannot "
                         "digest; link a normal archive (ar without T)")
    return data


def toolchain_root(install):
    """The toolchain's root from the driver's install directory (gcc
    -print-search-dirs' "install:", ROOT/LIB/gcc/TARGET/VERSION): ROOT, the
    directory the whole toolchain moves with; the install directory itself
    where it is not of that form. mk/firmware.mk passes it to --id-header as
    --input-root toolchain=ROOT."""
    parts = os.path.normpath(os.path.abspath(install)).split(os.sep)
    if len(parts) >= 5 and parts[-3] == "gcc":
        return os.sep.join(parts[:-4]) or os.sep
    return os.sep.join(parts) or os.sep


def file_key(path, roots=(), position=0):
    """The name an identity file is digested under: input_key's within the
    checkout or a named root (the toolchain's root as toolchain=ROOT,
    toolchain_root, so its install path never reaches the tag-id: the file's
    bytes do, review #1661 round 9); any other file (a specs file in a
    directory of its own, a header outside the checkout) by its position
    among such files, in the order given, and its file name, as
    external/N/NAME (review #1659): two such files of one name that swap
    their contents, or their order (the order the driver applies them),
    move the tag-id."""
    key = input_key(path, roots)
    if not os.path.isabs(key):
        return key
    return f"external/{position}/{os.path.basename(key)}"


def build_tag_name(name, identity, files=(), roots=(), skip=(), ordered=(), linked=()):
    """The build's tag name: name, then a SHA-256 over the build's identity
    text, then each file in ordered (the image's compiled objects, in link
    order: each must exist) by its name (input_key) and bytes in the order
    given, then, for each file in files, its name and its bytes in name order,
    so two images that differ in any of them get different tag-ids even where
    board, tier, application and version agree. A file in files that does not
    exist (a header the dependency scan could not find) is digested by its
    name alone; a path in skip (the header being written), or a missing file
    of its name (what -MG names before the header's first write), is left
    out."""
    h = hashlib.sha256()
    h.update(len(identity.encode()).to_bytes(4, "big") + identity.encode())
    h.update(len(ordered).to_bytes(4, "big"))
    for path in ordered:
        key = input_key(path, roots)
        data = read_link_input(path)
        h.update(len(key.encode()).to_bytes(4, "big") + key.encode()
                 + len(data).to_bytes(4, "big") + data)
    h.update(len(linked).to_bytes(4, "big"))
    for key, path in linked:
        data = read_link_input(path)
        h.update(len(key.encode()).to_bytes(4, "big") + key.encode()
                 + len(data).to_bytes(4, "big") + data)
    skip_names = {os.path.basename(p) for p in skip}
    skip = {os.path.abspath(p) for p in skip}
    entries = {}
    external = 0
    for path in files:
        gone = not os.path.exists(path) and os.path.basename(path) in skip_names
        # The file is opened by the path as given, as the compiler opened it
        # (review #1659 round 12): abspath folds "dir/link/../x" to "dir/x"
        # without following the link, which can name another file. abspath
        # only names it; one file is digested once, by the file it resolves to.
        p = os.path.abspath(path)
        real = os.path.realpath(path)
        if p not in skip and not gone and real not in entries:
            try:
                with open(path, "rb") as f:
                    data = f.read()
                rec = b"\x00" + len(data).to_bytes(4, "big") + data
            except FileNotFoundError:
                rec = b"\xff"
            key = file_key(p, roots, external)
            external += key.startswith("external/")
            entries[real] = (key, rec)
    # In name order: a file outside every root is named by its position, so
    # no host path decides the order and the order given still counts.
    for key, rec in sorted(entries.values()):
        h.update(len(key.encode()).to_bytes(4, "big") + key.encode() + rec)
    return f"{name}:{h.hexdigest()}"


def check_version(version):
    """A software version the claims set can carry as a 1- to 255-byte text
    string and the header as a C string literal and in a C comment: letters,
    digits and . + _ - only, so no quote, "*/", "$(", space or newline."""
    if not re.fullmatch(r"[0-9A-Za-z.+_-]{1,255}", version):
        raise ValueError(f"the software version must be 1 to 255 letters, digits "
                         f"and . + _ -, not {version!r}")


def check_tag_name(name):
    """A build name the header can name in its C comment: letters, digits and
    . + _ - : only, so no "*/" or newline ends the comment early."""
    if not re.fullmatch(r"[0-9A-Za-z.+_:-]{1,512}", name):
        raise ValueError(f"the tag name must be 1 to 512 letters, digits and . + _ - :, "
                         f"not {name!r}")


DER_HEADS = ("CLAIMS", "UCCS", "EVID_OCT", "EVID_EXT", "EXTS_SEQ", "EXTS_TAG")


def cbor_head_len(n):
    """uccs_v3.h's TFW_UCCS_V3_HEAD_LEN: a CBOR head's bytes for length n."""
    return 1 if n < 24 else 2 if n < 256 else 3


def der_forms(version_len, has_app, has_hsm=False, has_s=False):
    """The DER length form, 1 (81 n) or 2 (82 n n), of each head around the
    claims set in the alias certificate's evidence extension, innermost first
    (alias_tmpl_v3.c's order), and each head's content length.

    The claims set's own OCTET STRING head is one of them: its length is
    16 bits (claims-layout ADR decision 4, owner ruling 2040), and a version
    up to 255 bytes long takes it to 467, or to 510 with the security-event
    record's digest, which the alias template copies in two 8-bit steps
    (alias_tmpl_v3_der.h); a longer set is refused.

    The claims set's length is uccs_v3.h's TFW_UCCS_V3_LEN, with the HSM
    submods' 43 bytes where has_hsm and, where has_s, the "s" file-entry's 42
    and the array head's 1 when it is the second; each wider head lengthens what contains
    it, so each form is chosen from the length the heads inside it
    left. The software root's extensions [3] and SEQUENCE OF carry one byte
    more (its DiceTcbInfo's longer version); a version whose extra byte would
    change their form is refused, since one template serves both."""
    coswid = 24 + 11 + 3 + 43 + (45 if has_app else 0) \
        + ((42 if has_app else 43) if has_s else 0) + 2 + 1 \
        + cbor_head_len(version_len) + version_len
    claims = 70 + (43 if has_hsm else 0) + 8 + cbor_head_len(coswid) + coswid

    def form(n):
        if not 0x80 <= n <= 0xFFFF:
            raise ValueError(f"a {n}-byte DER content is outside the template's 81 and 82 forms")
        return 1 if n <= 0xFF else 2

    if claims > 2 * 0xFF:
        raise ValueError(f"a {version_len}-character version makes a {claims}-byte claims set; "
                         "the alias template carries at most 510")
    lens = {"CLAIMS": claims}
    lens["UCCS"] = 2 + form(lens["CLAIMS"]) + lens["CLAIMS"]
    lens["EVID_OCT"] = 2 + form(lens["UCCS"]) + lens["UCCS"]
    lens["EVID_EXT"] = 8 + 3 + 2 + form(lens["EVID_OCT"]) + lens["EVID_OCT"]
    lens["EXTS_SEQ"] = 32 + 2 + form(lens["EVID_EXT"]) + lens["EVID_EXT"]
    lens["EXTS_TAG"] = 2 + form(lens["EXTS_SEQ"]) + lens["EXTS_SEQ"]
    forms = {k: form(lens[k]) for k in DER_HEADS}
    for k in ("EXTS_SEQ", "EXTS_TAG"):
        if form(lens[k] + 1) != forms[k]:
            raise ValueError(f"a {version_len}-character version puts the software root's "
                             f"{k} head in another DER form than the alias certificate's")
    return forms, lens


# What an ESP-IDF image is built from beside this tree: ESP-IDF's components
# (sources, headers, linker scripts and fragments, prebuilt archives) and the
# CMake that drives them.
IDF_TREES = ("components", os.path.join("tools", "cmake"))
TREE_SKIP = (".git", "__pycache__")
HEADER_SUFFIXES = (".h", ".def", ".inc")
# The programs the driver runs, and the archives the link takes from the
# toolchain; the ones a build may do without are named as absent.
DRIVER_PROGRAMS = ("cc1", "cc1plus", "collect2", "as", "ld")
TOOLCHAIN_ARCHIVES = ("libc.a", "libm.a", "libgcc.a", "libstdc++.a", "libnosys.a")


def file_sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def pathless(text, roots):
    """text with each root's path replaced by the root's name, the innermost
    first, and the checkout's (the working directory) by ".". A path that
    only begins as a root does (ROOT-2/x) is left as it is."""
    places = {os.path.abspath(d): name for name, d in [(".", os.getcwd())] + list(roots)}
    for place in sorted(places, key=len, reverse=True):
        if os.path.dirname(place) != place:
            text = re.sub(re.escape(place) + r"(?![\w.+-])", lambda _, n=places[place]: n, text)
    return text


def tree_files(tree, suffixes=None):
    """The files under tree, those that end in one of suffixes where given.
    A tree that is not there is refused: it would add nothing, unseen."""
    if not os.path.isdir(tree):
        raise ValueError(f"{tree} is not a directory")
    for top, dirs, names in os.walk(tree):
        dirs[:] = [d for d in dirs if d not in TREE_SKIP]
        for name in names:
            if name not in TREE_SKIP and (suffixes is None or name.endswith(suffixes)):
                yield os.path.join(top, name)


def digest_lines(paths, roots):
    """One line per file, its name (input_key) and its SHA-256, in name
    order. A link to nothing is named so. A file outside the checkout and
    every root has no name but its path, and is refused."""
    lines = {}
    for path in paths:
        key = input_key(path, roots)
        if os.path.isabs(key):
            raise ValueError(f"{path} is outside the checkout and every --input-root, "
                             "so the tag-id has no name for it")
        gone = os.path.islink(path) and not os.path.exists(path)
        lines[key] = "link to nothing" if gone else file_sha256(path)
    return [f"{key} {lines[key]}" for key in sorted(lines)]


def compile_commands(build):
    """A CMake build's compile_commands.json as [(source, [compiler, argument...])]:
    a launcher in front of the compiler (ccache) is no part of what it
    compiles, and is dropped."""
    path = os.path.join(build, "compile_commands.json")
    with open(path, encoding="utf-8") as f:
        entries = json.load(f)
    out = []
    for e in entries:
        words = shlex.split(e["command"])
        first = next((i for i, w in enumerate(words) if w.startswith(("-", "@"))), 0)
        if first == 0:
            raise ValueError(f"{path}: no compiler and options in {e['command']!r}")
        out.append((os.path.join(e["directory"], e["file"]), words[first - 1:]))
    if not out:
        raise ValueError(f"{path} names no source")
    return out


def link_settings(build):
    """The flags and libraries of the image's link, from build.ninja."""
    path = os.path.join(build, "build.ninja")
    out, inside = [], False
    with open(path, encoding="utf-8") as f:
        for line in f:
            if line.startswith("build "):
                inside = re.match(r"build \S+\.(elf|axf): \S*EXECUTABLE_LINKER", line) is not None
            elif inside and re.match(r"  (FLAGS|LINK_FLAGS|LINK_LIBRARIES|LINK_PATH) = ", line):
                out.append(line.strip())
    if not any(line.startswith("LINK_LIBRARIES") for line in out):
        raise ValueError(f"{path} holds no link of an .elf or .axf with its libraries")
    return out


def tool_says(*command):
    r = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, text=True, env=dict(os.environ, LC_ALL="C"))
    if r.returncode != 0:
        raise ValueError(f"{' '.join(command)} failed: {r.stderr.strip()}")
    return r.stdout.strip()


def compiler_lines(compiler, options):
    """What a compiler is: its version text, and its own, its programs' and
    its archives' bytes, so one replaced in place moves the tag-id and the
    same one at another path does not."""
    lines = [os.path.basename(compiler) + " " + file_sha256(compiler),
             tool_says(compiler, "--version")]
    machine = [w for w in options if w.startswith(("-m", "-specs=", "--specs="))]
    asked = [("-print-prog-name=", n) for n in DRIVER_PROGRAMS] \
        + [("-print-file-name=", n) for n in TOOLCHAIN_ARCHIVES]
    for question, name in asked:
        path = tool_says(compiler, *machine, question + name)
        if not os.path.isabs(path) and name in DRIVER_PROGRAMS:
            path = shutil.which(path) or path
        if os.path.isabs(path):
            lines.append(f"{name} {file_sha256(path)}")
        elif name in ("cc1", "collect2", "as", "ld"):
            raise ValueError(f"{compiler} finds no {name}, which the build runs")
        else:
            lines.append(f"{name} absent")
    return lines


def esp_idf_identity(build, sdkconfig, trees, roots):
    """The text an ESP-IDF image's tag-id is drawn over (mk/arch/esp32-targets.mk),
    from a configured build directory, before anything in it compiles: the
    sdkconfig, every compile command, the link's settings, the bytes of each
    source they name, of every header under trees and of ESP-IDF's own
    components, the toolchain and the esptool that makes the image of the
    ELF. A source under the build directory is written by the build from
    those, and is named and not read, so a second build of one directory
    draws what the first did.

    Every path is named by its root, so two checkouts of one tree agree. The
    path of the secure-boot key is left out with its line: the key signs the
    image after layer 0's measurement is taken, and each build directory has
    its own."""
    roots = [(n, p) for name, d in roots for n, p in ((name, d), (name, os.path.realpath(d)))]
    idf = dict(roots).get("idf")
    if idf is None:
        raise ValueError("--esp-idf-build needs --input-root idf=DIR")
    commands = compile_commands(build)
    compilers = {}
    for _, words in commands:
        compilers.setdefault(words[0], words[1:])
    named = roots + [("toolchain", os.path.dirname(os.path.dirname(c))) for c in compilers]
    made = os.path.realpath(build) + os.sep
    files = [src for src, _ in commands if not os.path.realpath(src).startswith(made)]
    for tree in trees:
        files += tree_files(tree, HEADER_SUFFIXES)
    for tree in IDF_TREES:
        files += tree_files(os.path.join(idf, tree))
    with open(sdkconfig, encoding="utf-8") as f:
        config = [line for line in f.read().splitlines()
                  if not line.startswith("CONFIG_SECURE_BOOT_SIGNING_KEY=")]
    options = []
    for _, words in commands:
        options.append(json.dumps([os.path.basename(words[0])] + words[1:],
                                  ensure_ascii=False))
        for word in words[1:]:
            if word.startswith("@"):
                with open(os.path.join(build, word[1:]), encoding="utf-8") as f:
                    options.append(json.dumps([word, f.read()]))
    try:
        esptool = importlib.metadata.version("esptool")
    except importlib.metadata.PackageNotFoundError:
        raise ValueError("this Python has no esptool: run under ESP-IDF's") from None
    text = ["sdkconfig"] + config \
        + ["commands"] + sorted({pathless(o, named) for o in options}) \
        + ["link"] + link_settings(build) \
        + ["tools"] + [line for c in sorted(compilers, key=os.path.basename)
                       for line in compiler_lines(c, compilers[c])] \
        + ["esptool " + esptool, "files"] + digest_lines(files, roots)
    return pathless("\n".join(text), named)


# What TF-M's build reads beside sources and headers: CMake, the partitions'
# manifests, the templates it writes sources from, and its tools.
TFM_BUILD_SUFFIXES = (".cmake", "CMakeLists.txt", ".yaml", ".template", ".ld", ".py")

# An #include, behind it the macro of an #ifdef on the line before, if one is there.
_INCLUDE = re.compile(r'^(?:[ \t]*#[ \t]*ifdef[ \t]+(\w+)[ \t]*\n)?'
                      r'[ \t]*#[ \t]*include[ \t]+(?:["<]([^">\n]+)[">]|(\w+))', re.M)
_DEFINE = re.compile(r"^[ \t]*#[ \t]*define[ \t]+(\w+)", re.M)


def included_headers(commands, build, is_ours):
    """The checkout's headers that commands (compile_commands) reach, by the
    text of each file and no preprocessor run: some of what TF-M's sources
    include is written by the build, later. Every #include counts, whatever
    conditional it is in, so a header may be named that the compiler leaves
    out and never the other way round. is_ours tells a path in the checkout.
    A file outside it is read for what it includes directly; what TF-M's own
    headers hold is digested with its tree. An #include of a macro is followed
    through the command's -D, and in the checkout refused without one. The one
    conditional read is an #ifdef of that same macro on the line before (the
    board header of include/tfw/config.h, which the secure image has none of):
    without a -D the compiler leaves the #include out, and so is it here,
    unless a file read for the command defines the macro."""
    texts, found = {}, set()

    def read(path):
        """A file's #includes, and the macros it defines."""
        if path not in texts:
            with open(path, encoding="utf-8", errors="replace") as f:
                text = f.read()
            texts[path] = _INCLUDE.findall(text), set(_DEFINE.findall(text))
        return texts[path]

    def refuse(path, macro):
        raise ValueError(f"{path} includes {macro}, which no -D of its "
                         "compile command gives")

    for src, words in commands:
        dirs, defined, todo = [], {}, [src] if os.path.exists(src) else []
        for i, word in enumerate(words[1:], 1):
            m = re.match(r"(-I|-isystem|-iquote|-idirafter|-include|-D)=?(.*)", word, re.S)
            if not m:
                continue
            option = m.group(1)
            value = m.group(2) or (words[i + 1] if i + 1 < len(words) else "")
            if option == "-D":
                name, _, value = value.partition("=")
                defined[name] = value = value.strip('"<>')
            path = os.path.join(build, value)
            if option in ("-D", "-include"):
                if os.path.isfile(path) and is_ours(path):
                    todo.append(path)
            elif is_ours(path):
                dirs.append(path)
        seen, left_out = set(), {}
        while todo:
            path = os.path.realpath(todo.pop())
            if path in seen:
                continue
            seen.add(path)
            ours = is_ours(path)
            if ours and path != os.path.realpath(src):
                found.add(path)
            for guard, name, macro in read(path)[0]:
                if macro and macro not in defined:
                    if ours and guard != macro:
                        refuse(path, macro)
                    if ours:
                        left_out[macro] = path
                    continue
                for place in [os.path.dirname(path)] + dirs:
                    at = os.path.join(place, name or defined[macro])
                    if os.path.isfile(at) and is_ours(at):
                        todo.append(at)
                        break
        for macro, path in left_out.items():
            if any(macro in read(p)[1] for p in seen):
                refuse(path, macro)
    return sorted(found)


def tfm_identity(build, trees, roots):
    """The text the secure image's tag-id is drawn over (scripts/tfm-build.sh),
    from a configured TF-M build directory, before anything in it compiles:
    every compile command and the links' settings, MCUboot's settings for the
    secure image, the bytes of each source, of the checkout's headers they
    reach and of its build files under trees, of TF-M's headers and build
    files and those of the libraries TF-M fetched into the build directory,
    and the toolchain. BL2 is configured and built with the secure image, so
    its inputs are among these. The non-secure image's are not: a new one
    leaves the tag-id as it was.

    Every path is named by its root. A source the build writes is named and
    not read, as in esp_idf_identity."""
    tfm = dict(roots).get("tfm")
    if tfm is None:
        raise ValueError("--tfm-build needs --input-root tfm=DIR")
    roots = [(n, p) for name, d in roots + [("build", build)]
             for n, p in ((name, d), (name, os.path.realpath(d)))]
    commands = [(src, [shutil.which(words[0]) or words[0]] + words[1:])
                for src, words in compile_commands(build)]
    compilers = {}
    for _, words in commands:
        compilers.setdefault(words[0], words[1:])
    named = roots + [("toolchain", os.path.dirname(os.path.dirname(c))) for c in compilers]
    made = os.path.realpath(build) + os.sep
    fetched = os.path.join(made, "lib", "ext")
    libraries = [os.path.join(fetched, d) for d in sorted(os.listdir(fetched)) if d.endswith("-src")] \
        if os.path.isdir(fetched) else []
    outside = [os.path.realpath(d) + os.sep for _, d in roots]
    checkout = os.path.realpath(os.getcwd()) + os.sep

    def is_ours(path):
        path = os.path.realpath(path) + os.sep
        return path.startswith(checkout) and not path.startswith(tuple(outside))

    files = [src for src, _ in commands if not os.path.realpath(src).startswith(made)
             or os.path.realpath(src).startswith(tuple(d + os.sep for d in libraries))]
    files += included_headers(commands, build, is_ours)
    for tree in trees:
        files += tree_files(tree, TFM_BUILD_SUFFIXES)
    for tree in [tfm] + libraries:
        files += tree_files(tree, HEADER_SUFFIXES + TFM_BUILD_SUFFIXES)
    # The non-secure image is signed with settings of its own, by another
    # recipe (scripts/tfm-ns-sign.sh).
    with open(os.path.join(build, "CMakeCache.txt"), encoding="utf-8") as f:
        signing = sorted(line.strip() for line in f
                         if re.match(r"MCUBOOT_\w+:", line) and "_NS:" not in line)
    text = ["commands"] + sorted({pathless(json.dumps([os.path.basename(words[0])] + words[1:],
                                                      ensure_ascii=False), named)
                                  for _, words in commands}) \
        + ["signing"] + signing \
        + ["link"] + link_settings(build) \
        + ["tools"] + [line for c in sorted(compilers, key=os.path.basename)
                       for line in compiler_lines(c, compilers[c])] \
        + ["files"] + digest_lines(files, roots)
    return pathless("\n".join(text), named)


L0_SEAL = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                       "boot", "hal", "esp32", "l0_seal.py")


TFM_IMAGE_HASH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "tfm-image-hash.py")


def load_script(path):
    """The script at path as a module. boot/hal/esp32/l0_seal.py, which knows
    the sealed image's layout, needs cryptography, which ESP-IDF's Python
    carries; scripts/tfm-image-hash.py knows MCUboot's and needs nothing."""
    name = os.path.basename(path)[:-len(".py")].replace("-", "_")
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def signed_measurement(fs_name, path, tag_id):
    """The hash BL2 verifies the signed image at path by and records for it,
    which the certificate states as layer fs_name: computed here over the
    signed bytes, and refused where the image carries another
    (IMAGE_TLV_SHA256). The secure image, whose layer is "s", holds the
    tag-id it puts in the evidence, so one without tag_id is another build's;
    the non-secure image puts none there and holds none."""
    script = load_script(TFM_IMAGE_HASH)
    with open(path, "rb") as f:
        data = f.read()
    try:
        digest = script.image_hash(data)
    except script.ImageError as e:
        raise ValueError(f"{path}: {e}") from None
    if fs_name == "s" and tag_id not in data:
        raise ValueError(f"{path} does not carry the tag-id {tag_id.hex()}: it is another build's")
    return digest


def sealed_measurement(path, tag_id):
    """The SHA-256 layer 0 measures of the sealed ESP-IDF image at path, and
    hands to the firmware as its measurement (boot/hal/esp32/boot_l0.c): the
    image's appended one, checked against the image and against the trailer
    the sealer wrote after it. An image that is not sealed is refused, since
    sealing changes the digest, and so is one that does not carry tag_id: the
    reference would describe another build's image."""
    try:
        l0_seal = load_script(L0_SEAL)
    except ImportError as e:
        raise ValueError(f"--sealed-image needs ESP-IDF's Python: {e}") from None
    with open(path, "rb") as f:
        img = f.read()
    try:
        unsigned, digest = l0_seal.unsigned_image(img)
    except l0_seal.SealError as e:
        raise ValueError(f"{path}: {e}") from None
    measurement = unsigned[digest:]
    signed = img[len(unsigned):][:l0_seal.TR_SIGNED_LEN]
    if not img.startswith(unsigned) or not signed.startswith(
            l0_seal.TRAILER_MAGIC.to_bytes(4, "little")) or not signed.endswith(measurement):
        raise ValueError(f"{path} is not a sealed image: no trailer names its SHA-256")
    if tag_id not in unsigned[:digest]:
        raise ValueError(f"{path} does not carry the tag-id {tag_id.hex()}: it is another build's")
    return measurement


def layer_names(has_app, has_s):
    """An image's layers, as its evidence lists them."""
    return "fw" + (", app" if has_app else "") + (", s" if has_s else "")


def id_header(tag_name, version, has_app, has_hsm=False, has_s=False):
    """The header the firmware build writes for alias_tmpl_v3.c alone: the
    image's tag-id and software version. Nothing else includes it, so a new
    tag-id recompiles that one object (the layout numbers are in
    layout_header's file, which does not depend on the tag-id)."""
    check_version(version)
    check_tag_name(tag_name)
    der_forms(len(version), has_app, has_hsm, has_s)
    tag_id = tag_id_for(tag_name)
    if len(tag_id) != 16:
        raise ValueError(f"a tag-id is a 16-byte UUID, not {len(tag_id)} bytes")
    lines = [
        "/* Written by scripts/ref_coswid.py --id-header for one image: do not edit.",
        f" * tag name {tag_name}",
        f" * layers {layer_names(has_app, has_s)} */",
        "#define TFW_ALIAS_V3_TAG_ID " + ",".join(f"0x{b:02X}" for b in tag_id),
        f'#define TFW_ALIAS_V3_SW_VERSION "{version}"',
    ]
    return "\n".join(lines) + "\n"


def layout_header(version, has_app, both_sets=False, has_hsm=False, has_s=False):
    """The header alias_tmpl_v3.h, alias_tmpl_v3_app.h and their _hsm and _s
    counterparts include: the software version's length and the DER forms of
    the layer set's heads around the claims set (both sets' with both_sets,
    for the host tests' shared stand-in), named _HSM where has_hsm, the image
    keeping the security-event record, and _S where has_s, the secure image
    under TF-M. It depends on the version and the
    layer set only, never on the tag-id, which is a fixed 16 bytes."""
    check_version(version)
    more = ("_HSM" if has_hsm else "") + ("_S" if has_s else "")
    lines = [
        "/* Written by scripts/ref_coswid.py --layout-header for one image: do not edit.",
        f" * layers {layer_names(has_app or both_sets, has_s)} */",
        f"#define TFW_ALIAS_V3_SW_VERSION_LEN {len(version)}u",
        "/* The DER length form, 1 (81 n) or 2 (82 n n), of each head around the",
        " * claims set, per layer set (alias_tmpl_v3.h FW, alias_tmpl_v3_app.h APP,",
        " * _HSM with the security-event record, and _S with the secure image's layer). */",
    ]
    sets = (("FW", False), ("APP", True))
    for name, app in sets if both_sets else [sets[1 if has_app else 0]]:
        forms, _ = der_forms(len(version), app, has_hsm, has_s)
        lines += [f"#define TFW_ALIAS_V3_{name}{more}_F_{k} {forms[k]}" for k in DER_HEADS]
    return "\n".join(lines) + "\n"


def read_id_header(path):
    """The tag-id and software version an --id-header file carries: what the
    firmware was compiled with, so its reference cannot drift from it."""
    with open(path, encoding="ascii") as f:
        text = f.read()
    t = re.search(r"^#define TFW_ALIAS_V3_TAG_ID ((?:0x[0-9A-F]{2},){15}0x[0-9A-F]{2})$", text, re.M)
    v = re.search(r'^#define TFW_ALIAS_V3_SW_VERSION "([^"\\]+)"$', text, re.M)
    if not (t and v):
        raise ValueError(f"{path} is not a ref_coswid.py --id-header file")
    return bytes(int(b, 16) for b in t.group(1).split(",")), v.group(1)


def write_if_changed(path, data):
    """Write data to path only when the bytes differ, so make rebuilds only
    what a real change reaches. A path that exists and is not a regular file
    (a device such as /dev/null, a FIFO, a directory) is refused before any
    read or temporary file (review #1645 round 4): the atomic rename would
    replace it with a file, and reading a FIFO would block. The directory
    entry itself is checked (lstat), so a symbolic link is refused too, a
    dangling one included (review #1645 round 5): a link to matching bytes
    would publish whatever its referent later holds, and a dangling one is
    not an absent destination. The read does not follow a link either.
    The temporary mkstemp makes is mode 0600, so it is given the replaced
    file's permission bits, or 0o666 less the umask for a new file (review
    #1655): a replaced reference keeps the read access others had."""
    try:
        st = os.lstat(path)
    except FileNotFoundError:
        st = None
    if st is not None and stat.S_ISLNK(st.st_mode):
        raise ValueError(f"{path} is a symbolic link; refusing to read or replace it")
    if st is not None and not stat.S_ISREG(st.st_mode):
        raise ValueError(f"{path} exists and is not a regular file; refusing to replace it")
    try:
        with os.fdopen(os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), "rb") as f:
            if f.read() == data:
                return
    except FileNotFoundError:
        pass
    if st is not None:
        mode = stat.S_IMODE(st.st_mode)
    else:
        umask = os.umask(0)
        os.umask(umask)
        mode = 0o666 & ~umask
    fd, tmp = tempfile.mkstemp(prefix=os.path.basename(path) + ".", suffix=".tmp",
                               dir=os.path.dirname(path) or ".")
    try:
        os.fchmod(fd, mode)
        with os.fdopen(fd, "wb") as f:
            f.write(data)
        os.replace(tmp, path)
    except BaseException:
        os.unlink(tmp)
        raise


def write_or_refuse(path, data):
    """write_if_changed for main: 0 when written or unchanged, 2 with the
    reason on stderr when the destination is refused."""
    try:
        write_if_changed(path, data)
    except ValueError as e:
        print(f"ref_coswid: {e}", file=sys.stderr)
        return 2
    return 0


def head(major, n):
    if n < 24:
        return bytes([(major << 5) | n])
    if n < 0x100:
        return bytes([(major << 5) | 24, n])
    if n < 0x10000:
        return bytes([(major << 5) | 25]) + n.to_bytes(2, "big")
    return bytes([(major << 5) | 26]) + n.to_bytes(4, "big")


def uint(n):
    return head(0, n)


def bstr(b):
    return head(2, len(b)) + b


def tstr(s):
    b = s.encode("ascii")
    return head(3, len(b)) + b


def reference(tag_id, version, layers):
    """The image's reference CoSWID, deterministic CBOR. layers is a list of
    (fs-name, sha-256) in the evidence's order."""
    if len(tag_id) != 16:
        raise ValueError(f"a tag-id is a 16-byte UUID, not {len(tag_id)} bytes")
    check_version(version)
    if not layers:
        raise ValueError("an image has at least one layer")
    entries = b""
    named = set()
    for fs_name, digest in layers:
        if fs_name not in LAYERS:
            raise ValueError(f"fs-name {fs_name!r} is not one of the ADR's layers {LAYERS}")
        if fs_name in named:
            raise ValueError(f"layer {fs_name!r} is given twice: a reference names each layer once")
        named.add(fs_name)
        if len(digest) != 32:
            raise ValueError(f"a sha-256 digest is 32 bytes, not {len(digest)}")
        if digest == MISSING:
            raise ValueError(f"layer {fs_name!r}: 32 zero bytes is the digest the firmware "
                             "sends for a missing measurement, never a reference")
        entries += (head(5, 2)
                    + uint(CO_HASH) + head(4, 2) + uint(NI_SHA256) + bstr(digest)
                    + uint(CO_FS_NAME) + tstr(fs_name))
    files = entries if len(layers) == 1 else head(4, len(layers)) + entries
    entity = (head(5, 2)
              + uint(CO_ENTITY_NAME) + tstr(SOFTWARE_NAME)
              + uint(CO_ROLE) + uint(ROLE_TAG_CREATOR))
    return (head(5, 6)
            + uint(CO_TAG_ID) + bstr(tag_id)
            + uint(CO_SOFTWARE_NAME) + tstr(SOFTWARE_NAME)
            + uint(CO_ENTITY) + entity
            + uint(CO_PAYLOAD) + head(5, 1) + uint(CO_FILE) + files
            + uint(CO_TAG_VERSION) + uint(0)
            + uint(CO_SOFTWARE_VERSION) + tstr(version))


def main(argv=None):
    ap = argparse.ArgumentParser(description="Write an image's reference CoSWID.")
    ap.add_argument("--tag-id-for", metavar="NAME",
                    help="print the tag-id for the build's NAME and exit")
    ap.add_argument("--c", action="store_true",
                    help="with --tag-id-for: print it as a C byte list")
    ap.add_argument("--tag-name", help="the build's name, whose tag-id the tag carries")
    ap.add_argument("--version", help="the image's software version")
    ap.add_argument("--tag-name-env", metavar="VAR",
                    help="take --tag-name from the environment variable VAR (the build "
                         "passes it so, never through a shell's quotes)")
    ap.add_argument("--version-env", metavar="VAR",
                    help="take --version from the environment variable VAR")
    ap.add_argument("--layer", action="append", default=[], metavar="FS=HEX",
                    help="a layer's fs-name and sha-256 (64 hex digits), in order")
    ap.add_argument("--out", help="the file to write")
    ap.add_argument("--id-header", metavar="FILE",
                    help="write the firmware's tag-id and version header to FILE "
                         "(with --tag-name and --version) and exit")
    ap.add_argument("--layout-header", metavar="FILE",
                    help="write the layout header (the version's length and the DER "
                         "forms, never the tag-id) to FILE (with --version) and exit")
    ap.add_argument("--app", action="store_true",
                    help="with --id-header or --layout-header: the image carries the "
                         "\"app\" layer")
    ap.add_argument("--hsm", action="store_true",
                    help="with --id-header or --layout-header: the image keeps the "
                         "security-event record and its claims set carries the digest")
    ap.add_argument("--secure", action="store_true",
                    help="with --id-header or --layout-header: the secure image under "
                         "TF-M, whose certificate carries the \"s\" layer beside \"fw\"")
    ap.add_argument("--identity-env", metavar="VAR",
                    help="with --id-header: the environment variable holding the "
                         "build's identity text, digested into the tag name")
    ap.add_argument("--identity-file", action="append", default=[], metavar="FILE",
                    help="with --id-header: a file whose bytes are part of the build's identity")
    ap.add_argument("--object", action="append", default=[], metavar="FILE",
                    help="with --id-header: a compiled object of the image, in link order, "
                         "whose name and bytes are part of the build's identity")
    ap.add_argument("--inputs", metavar="FILE",
                    help="with --id-header: a make dependency list (cc -MM -MG) whose "
                         "prerequisites' names and bytes are part of the build's identity")
    ap.add_argument("--link-trace", metavar="FILE",
                    help="with --id-header: a probe link's --verbose output; every file "
                         "the link opened (libraries, crt objects, linker scripts) is "
                         "part of the build's identity by its bytes, in the order opened")
    ap.add_argument("--link-tmp", action="append", default=[], metavar="DIR",
                    help="with --link-trace: the probe's temporary directory, whose files "
                         "(LTO's partitions) are left out")
    ap.add_argument("--tools", metavar="FILE",
                    help="with --id-header: the toolchain's version text (compiler, "
                         "objcopy) and the digests of the programs it runs, part of the "
                         "build's identity")
    ap.add_argument("--input-root", action="append", default=[], metavar="NAME=DIR",
                    help="with --id-header: name the inputs under DIR as NAME/...")
    ap.add_argument("--esp-idf-build", metavar="DIR",
                    help="with --id-header: a configured ESP-IDF build directory, whose "
                         "compile commands, sources, link and tools are part of the "
                         "build's identity (with --sdkconfig and --input-root idf=DIR)")
    ap.add_argument("--sdkconfig", metavar="FILE",
                    help="with --esp-idf-build: the sdkconfig it was configured with")
    ap.add_argument("--input-tree", action="append", default=[], metavar="DIR",
                    help="with --esp-idf-build: a directory whose headers are part of the "
                         "build's identity; with --tfm-build: one whose build files are")
    ap.add_argument("--tfm-build", metavar="DIR",
                    help="with --id-header: a configured TF-M build directory, whose compile "
                         "commands, sources, links and tools are part of the secure image's "
                         "identity (with --identity-env and --input-root tfm=DIR)")
    ap.add_argument("--signed-image", action="append", default=[], metavar="FS=FILE",
                    help="with --from-header: an image signed for MCUboot, whose "
                         "IMAGE_TLV_SHA256, checked against its bytes, is the layer's digest")
    ap.add_argument("--sealed-image", metavar="FILE",
                    help="with --from-header: the ESP32 image layer 0's sealer wrote; its "
                         "measurement is the \"fw\" layer")
    ap.add_argument("--from-header", metavar="FILE",
                    help="take the tag-id and version from an --id-header FILE")
    a = ap.parse_args(argv)
    for opt, var in (("tag_name", a.tag_name_env), ("version", a.version_env)):
        if var is not None:
            if getattr(a, opt) is not None:
                print(f"ref_coswid: --{opt.replace('_', '-')} and --{opt.replace('_', '-')}-env "
                      "are exclusive", file=sys.stderr)
                return 2
            if var not in os.environ:
                print(f"ref_coswid: {var} is unset", file=sys.stderr)
                return 2
            setattr(a, opt, os.environ[var])
    if a.tag_id_for is not None:
        t = tag_id_for(a.tag_id_for)
        print(",".join(f"0x{b:02X}" for b in t) if a.c else t.hex())
        return 0
    if a.layout_header is not None:
        if not a.version:
            print("ref_coswid: --layout-header needs --version", file=sys.stderr)
            return 2
        try:
            text = layout_header(a.version, a.app, has_hsm=a.hsm, has_s=a.secure)
        except ValueError as e:
            print(f"ref_coswid: {e}", file=sys.stderr)
            return 2
        return write_or_refuse(a.layout_header, text.encode("ascii"))
    if a.esp_idf_build is None and (a.sdkconfig is not None
                                    or a.input_tree and a.tfm_build is None):
        print("ref_coswid: --sdkconfig and --input-tree need --esp-idf-build",
              file=sys.stderr)
        return 2
    if a.esp_idf_build is not None and a.tfm_build is not None:
        print("ref_coswid: --esp-idf-build and --tfm-build are exclusive", file=sys.stderr)
        return 2
    if a.tfm_build is not None and not (a.id_header and a.identity_env):
        print("ref_coswid: --tfm-build needs --id-header and --identity-env", file=sys.stderr)
        return 2
    if a.signed_image and a.from_header is None:
        print("ref_coswid: --signed-image needs --from-header", file=sys.stderr)
        return 2
    if a.esp_idf_build is not None and not (a.id_header and a.identity_env and a.sdkconfig):
        print("ref_coswid: --esp-idf-build needs --id-header, --identity-env and --sdkconfig",
              file=sys.stderr)
        return 2
    if a.sealed_image is not None and (a.from_header is None
                                       or any(s.startswith("fw=") for s in a.layer)):
        print("ref_coswid: --sealed-image needs --from-header, and gives \"fw\" itself", file=sys.stderr)
        return 2
    if a.id_header is not None:
        if not (a.tag_name and a.version):
            print("ref_coswid: --id-header needs --tag-name and --version", file=sys.stderr)
            return 2
        name = a.tag_name
        try:
            check_version(a.version)
            check_tag_name(name)
        except ValueError as e:
            print(f"ref_coswid: {e}", file=sys.stderr)
            return 2
        if a.identity_env is not None:
            identity = os.environ.get(a.identity_env, "")
            if not identity.strip():
                print(f"ref_coswid: --identity-env {a.identity_env} is unset or empty",
                      file=sys.stderr)
                return 2
            roots = []
            for spec in a.input_root:
                root_name, eq, root = spec.partition("=")
                if not (eq and root_name and root):
                    print(f"ref_coswid: --input-root wants NAME=DIR, not {spec!r}", file=sys.stderr)
                    return 2
                roots.append((root_name, root))
            try:
                files = list(a.identity_file) + (read_inputs(a.inputs) if a.inputs else [])
                # The two generated headers are named by the build directory's
                # path, which is not part of what is built: the id header is
                # this output, the layout header's bytes are the version's
                # and the layer set's, both already in the name.
                layout = os.path.join(os.path.dirname(a.id_header), "alias_v3_layout.h")
                linked = []
                if a.link_trace:
                    trace, linked = read_link_trace(a.link_trace, roots, a.link_tmp, a.object)
                    identity += "\nlink=" + trace
                if a.tools:
                    with open(a.tools, encoding="utf-8", errors="replace") as f:
                        identity += "\ntools=" + f.read()
                if a.esp_idf_build:
                    identity += "\nesp-idf=" + esp_idf_identity(a.esp_idf_build, a.sdkconfig,
                                                                a.input_tree, roots)
                if a.tfm_build:
                    identity += "\ntf-m=" + tfm_identity(a.tfm_build, a.input_tree, roots)
                name = build_tag_name(name, identity, files, roots, skip=[a.id_header, layout],
                                      ordered=a.object, linked=linked)
            except (OSError, ValueError) as e:
                print(f"ref_coswid: {e}", file=sys.stderr)
                return 2
        try:
            text = id_header(name, a.version, a.app, a.hsm, a.secure)
        except ValueError as e:
            print(f"ref_coswid: {e}", file=sys.stderr)
            return 2
        return write_or_refuse(a.id_header, text.encode("ascii"))
    if a.from_header is not None:
        try:
            tag_id, version = read_id_header(a.from_header)
        except (OSError, ValueError) as e:
            print(f"ref_coswid: {e}", file=sys.stderr)
            return 2
        if not a.out:
            print("ref_coswid: --out is required", file=sys.stderr)
            return 2
    elif not (a.tag_name and a.version and a.out):
        print("ref_coswid: --tag-name, --version and --out are required", file=sys.stderr)
        return 2
    else:
        tag_id, version = tag_id_for(a.tag_name), a.version
    layers = []
    for spec in a.layer:
        fs_name, _, digest = spec.partition("=")
        if not re.fullmatch(r"[0-9a-fA-F]{64}", digest):
            print(f"ref_coswid: --layer {fs_name}: the digest must be 64 hex digits, not {digest!r}",
                  file=sys.stderr)
            return 2
        layers.append((fs_name, bytes.fromhex(digest)))
    try:
        if a.sealed_image is not None:
            layers.insert(0, ("fw", sealed_measurement(a.sealed_image, tag_id)))
        for spec in reversed(a.signed_image):
            fs_name, eq, path = spec.partition("=")
            if not (eq and fs_name and path):
                raise ValueError(f"--signed-image wants FS=FILE, not {spec!r}")
            layers.insert(0, (fs_name, signed_measurement(fs_name, path, tag_id)))
        tag = reference(tag_id, version, layers)
    except (OSError, ValueError) as e:
        print(f"ref_coswid: {e}", file=sys.stderr)
        return 2
    return write_or_refuse(a.out, tag)


if __name__ == "__main__":
    sys.exit(main())
