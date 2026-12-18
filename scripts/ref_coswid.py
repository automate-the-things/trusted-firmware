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
import os
import re
import stat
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
    tree in two directories name each file alike."""
    p = os.path.abspath(path)
    for name, root in roots:
        root = os.path.abspath(root)
        if p.startswith(root + os.sep):
            return name + "/" + os.path.relpath(p, root)
    cwd = os.getcwd()
    if p.startswith(cwd + os.sep):
        return os.path.relpath(p, cwd)
    return p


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
    where it is not of that form."""
    parts = os.path.normpath(os.path.abspath(install)).split(os.sep)
    if len(parts) >= 5 and parts[-3] == "gcc":
        return os.sep.join(parts[:-4]) or os.sep
    return os.sep.join(parts) or os.sep


def read_tools(text):
    """The --tools file's identity text and the toolchain's root: its one
    line "install: DIR" (gcc -print-search-dirs') names the driver's install
    directory, whose root (toolchain_root) names the toolchain's files, and
    is left out of the text, so the install path never reaches the tag-id
    (review #1661 round 10). None for the root where no line names one; more
    than one is refused."""
    keep, installs = [], []
    for line in text.splitlines(keepends=True):
        if line.startswith("install: "):
            installs.append(line[len("install: "):].rstrip("\n"))
        else:
            keep.append(line)
    if len(installs) > 1:
        raise ValueError("the tools file names more than one install directory")
    if installs and not installs[0]:
        raise ValueError("the tools file names an empty install directory")
    return "".join(keep), (toolchain_root(installs[0]) if installs else None)


def file_key(path, roots=(), toolchain=None):
    """The name an identity file is digested under (review #1661 round 9):
    input_key's within the checkout or a named root; any other file (the
    toolchain's specs files, a header outside the checkout) by its path
    relative to the toolchain's root (toolchain_root) where it lies under
    it, else by its file name, each as toolchain/..., so the toolchain's
    install path never reaches the tag-id: the file's bytes do."""
    key = input_key(path, roots)
    if not os.path.isabs(key):
        return key
    if toolchain:
        root = os.path.abspath(toolchain)
        if key.startswith(root.rstrip(os.sep) + os.sep):
            return "toolchain/" + os.path.relpath(key, root)
    return "toolchain/" + os.path.basename(key)


def build_tag_name(name, identity, files=(), roots=(), skip=(), ordered=(), linked=(),
                   toolchain=None):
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
    for path in files:
        gone = not os.path.exists(path) and os.path.basename(path) in skip_names
        p = os.path.abspath(path)
        if p not in skip and not gone and p not in entries:
            try:
                with open(p, "rb") as f:
                    data = f.read()
                rec = b"\x00" + len(data).to_bytes(4, "big") + data
            except FileNotFoundError:
                rec = b"\xff"
            entries[p] = (file_key(p, roots, toolchain), rec)
    # Two files of one name (two files of one file name outside the checkout
    # and the toolchain's root) with different bytes are refused (review
    # #1661 round 10): ordered by their bytes, their contents could swap and
    # keep the tag-id though the build reads each where the other was.
    recs = {}
    for p, (key, rec) in entries.items():
        recs.setdefault(key, {}).setdefault(rec, p)
    for key, by_rec in recs.items():
        if len(by_rec) > 1:
            raise ValueError(f"{', '.join(sorted(by_rec.values()))}: files of one name, {key}, "
                             "with different bytes, outside the checkout and the toolchain's "
                             "root: the tag-id could not tell which is read where; rename one")
    # In name order; files of one name have one content, so no path decides it.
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


def der_forms(version_len, has_app):
    """The DER length form, 1 (81 n) or 2 (82 n n), of each head around the
    claims set in the alias certificate's evidence extension, innermost first
    (alias_tmpl_v3.c's order), and each head's content length.

    The claims set's own OCTET STRING head is one of them: its length is
    16 bits (claims-layout ADR decision 4, owner ruling 2040), and a version
    up to 255 bytes long takes it to 472, which the alias template copies in
    two 8-bit steps (alias_tmpl_v3_der.h); a longer set is refused.

    The claims set's length is uccs_v3.h's TFW_UCCS_V3_LEN without the HSM
    submods (version 3 refuses HSM_DEFS); each wider head lengthens what
    contains it, so each form is chosen from the length the heads inside it
    left. The software root's extensions [3] and SEQUENCE OF carry one byte
    more (its DiceTcbInfo's longer version); a version whose extra byte would
    change their form is refused, since one template serves both."""
    coswid = 24 + 11 + 3 + 43 + (45 if has_app else 0) + 2 + 1 \
        + cbor_head_len(version_len) + version_len
    claims = 75 + 8 + cbor_head_len(coswid) + coswid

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


def id_header(tag_name, version, has_app):
    """The header the firmware build writes for alias_tmpl_v3.c alone: the
    image's tag-id and software version. Nothing else includes it, so a new
    tag-id recompiles that one object (the layout numbers are in
    layout_header's file, which does not depend on the tag-id)."""
    check_version(version)
    check_tag_name(tag_name)
    der_forms(len(version), has_app)
    tag_id = tag_id_for(tag_name)
    if len(tag_id) != 16:
        raise ValueError(f"a tag-id is a 16-byte UUID, not {len(tag_id)} bytes")
    lines = [
        "/* Written by scripts/ref_coswid.py --id-header for one image: do not edit.",
        f" * tag name {tag_name}",
        f" * layers {'fw, app' if has_app else 'fw'} */",
        "#define TFW_ALIAS_V3_TAG_ID " + ",".join(f"0x{b:02X}" for b in tag_id),
        f'#define TFW_ALIAS_V3_SW_VERSION "{version}"',
    ]
    return "\n".join(lines) + "\n"


def layout_header(version, has_app, both_sets=False):
    """The header alias_tmpl_v3.h and alias_tmpl_v3_app.h include: the
    software version's length and the DER forms of the layer set's heads
    around the claims set (both sets' with both_sets, for the host tests'
    shared stand-in). It depends on the version and the layer set only, never
    on the tag-id, which is a fixed 16 bytes."""
    check_version(version)
    lines = [
        "/* Written by scripts/ref_coswid.py --layout-header for one image: do not edit.",
        f" * layers {'fw, app' if has_app or both_sets else 'fw'} */",
        f"#define TFW_ALIAS_V3_SW_VERSION_LEN {len(version)}u",
        "/* The DER length form, 1 (81 n) or 2 (82 n n), of each head around the",
        " * claims set, per layer set (alias_tmpl_v3.h FW, alias_tmpl_v3_app.h APP). */",
    ]
    sets = (("FW", False), ("APP", True))
    for name, app in sets if both_sets else [sets[1 if has_app else 0]]:
        forms, _ = der_forms(len(version), app)
        lines += [f"#define TFW_ALIAS_V3_{name}_F_{k} {forms[k]}" for k in DER_HEADS]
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
    for fs_name, digest in layers:
        if fs_name not in LAYERS:
            raise ValueError(f"fs-name {fs_name!r} is not one of the ADR's layers {LAYERS}")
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
                         "build's identity; its line \"install: DIR\" (gcc "
                         "-print-search-dirs') is not: an identity file outside the "
                         "checkout and every --input-root is named by its path under the "
                         "toolchain's root, DIR's, never by its host path")
    ap.add_argument("--input-root", action="append", default=[], metavar="NAME=DIR",
                    help="with --id-header: name the inputs under DIR as NAME/...")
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
            text = layout_header(a.version, a.app)
        except ValueError as e:
            print(f"ref_coswid: {e}", file=sys.stderr)
            return 2
        return write_or_refuse(a.layout_header, text.encode("ascii"))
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
                toolchain = None
                if a.tools:
                    with open(a.tools, encoding="utf-8", errors="replace") as f:
                        tools, toolchain = read_tools(f.read())
                    identity += "\ntools=" + tools
                name = build_tag_name(name, identity, files, roots, skip=[a.id_header, layout],
                                      ordered=a.object, linked=linked, toolchain=toolchain)
            except (OSError, ValueError) as e:
                print(f"ref_coswid: {e}", file=sys.stderr)
                return 2
        try:
            text = id_header(name, a.version, a.app)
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
        tag = reference(tag_id, version, layers)
    except ValueError as e:
        print(f"ref_coswid: {e}", file=sys.stderr)
        return 2
    return write_or_refuse(a.out, tag)


if __name__ == "__main__":
    sys.exit(main())
