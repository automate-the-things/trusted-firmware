#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The files of a release (docs/development/releasing.md). `make release-assets`,
# which .github/workflows/release-on-push.yml runs, runs `version`, `output` and
# `assemble`. The rest are the decisions for a release of a tag a person made
# (-rc.N, X.Y.Z); no workflow runs them. Nothing here reaches the network: a
# forge answer is a JSON file its caller fetched.
#
#   release_assets.py version V                     refuse V unless it is a release version
#   release_assets.py output D                      refuse D unless `assemble` may write it
#   release_assets.py assemble ... BOARD:TIER=DIR ...
#                                                   collect, check and hash the file set
#   release_assets.py verify --dir D --version V --commit C
#                                                   check an assembled set again
#   release_assets.py tag --tag T                   the commit, version and pre-release flag of a
#                                                   tag on main, as name=value lines
#   release_assets.py ci --commit C --runs F        refuse unless main's CI run on C is green
#   release_assets.py state --tag T --releases F    the id of T's draft release, or nothing;
#                                                   refuse a public one
#   release_assets.py plan --dir D --assets F       what completes a draft: "delete ID" and
#                                                   "upload NAME" lines
#   release_assets.py attached --dir D --assets F   refuse unless exactly D's files are attached

import argparse
import hashlib
import json
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile

SUMS = "SHA256SUMS"
LICENSE = "LICENSE"
IMAGE = "trusted-firmware"

# The release kinds of the handbook's release-versioning.md: X.Y.Z, -alpha and -rc.N.
VERSION = re.compile(r"(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)(-alpha|-rc\.[1-9][0-9]*)?")
COMMIT = re.compile(r"[0-9a-f]{40}")
SHA256 = re.compile(r"[0-9a-f]{64}")
ROW = re.compile(r"([a-z0-9][a-z0-9-]*):([a-z0-9]+)=(.+)")
SUMS_LINE = re.compile(r"([0-9a-f]{64})  ([A-Za-z0-9][A-Za-z0-9._-]*)")


class Refused(Exception):
    """Why there is no release. main() prints it and exits 1."""


def check_version(version):
    if not VERSION.fullmatch(version):
        raise Refused(f"{version!r} is not a release version: X.Y.Z, X.Y.Z-alpha or X.Y.Z-rc.N")
    return version


def check_commit(commit):
    if not COMMIT.fullmatch(commit):
        raise Refused(f"{commit!r} is not a full commit id")
    return commit


def digest(path):
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def regular(path):
    """path, refused unless it is a regular file: a symbolic link is not followed."""
    try:
        mode = os.lstat(path).st_mode
    except FileNotFoundError:
        raise Refused(f"{path} is missing") from None
    if not stat.S_ISREG(mode):
        raise Refused(f"{path} is not a regular file")
    return path


def load_json(path):
    with open(path, encoding="utf-8") as f:
        try:
            return json.load(f)
        except ValueError as e:
            raise Refused(f"{path} is not JSON: {e}") from None


# ------------------------------------------------------------- the file set

def check_manifest(directory, name, version, commit):
    """The provenance manifest directory/name.json, held to the release's version
    and commit and to the .bin beside it."""
    path = os.path.join(directory, name + ".json")
    m = load_json(regular(path))
    if not isinstance(m, dict):
        raise Refused(f"{path} is not a provenance manifest")
    for key, want in (("version", version), ("source_commit", commit)):
        if m.get(key) != want:
            raise Refused(f"{path}: {key} is {m.get(key)!r}, not {want!r}")
    if f"{m.get('board')}-{m.get('crypto_tier')}" != name:
        raise Refused(f"{path} describes {m.get('board')} {m.get('crypto_tier')}")
    for key in ("fwhash_sha256", "hex_sha256"):
        if not SHA256.fullmatch(str(m.get(key))):
            raise Refused(f"{path}: {key} is not a SHA-256 digest")
    image = regular(os.path.join(directory, name + ".bin"))
    if os.path.getsize(image) != m.get("image_len") or digest(image) != m["fwhash_sha256"]:
        raise Refused(f"{image} is not the image {path} measures")
    return m


def find_hex(directory, name, want):
    """The HEX the manifest hashes, from directory, where the build of the row's
    default image puts it. A PROVISION=1 build has a directory of its own beside it
    (mk/firmware.mk's FW_VARIANT, <tier>-prov...), and its provenance has the
    production image's name: when the digest is one of those, the refusal says so."""
    path = os.path.join(directory, IMAGE + ".hex")
    root, own = os.path.split(directory)
    for variant in sorted(os.listdir(root)) if os.path.isdir(root) else []:
        other = os.path.join(root, variant, IMAGE + ".hex")
        if "-prov" in variant and os.path.isfile(other) and (variant == own or digest(other) == want):
            raise Refused(f"the image of {name} is a provisioning image ({other})")
    if digest(regular(path)) != want:
        raise Refused(f"{path} does not hash to the hex_sha256 of {name}.json")
    return path


def check_only(directory, expected, what):
    """Refuse a file in directory that is not expected. A dot file is a tool's
    own: provenance-one keeps its locks there."""
    extra = sorted(n for n in os.listdir(directory) if not n.startswith(".") and n not in expected)
    if extra:
        raise Refused(f"unexpected in {what} {directory}: {' '.join(extra)}; run make clean first")


def write_sums(directory):
    names = sorted(os.listdir(directory))
    with open(os.path.join(directory, SUMS), "w", encoding="ascii") as f:
        for n in names:
            f.write(f"{digest(os.path.join(directory, n))}  {n}\n")


def read_sums(directory):
    """{name: digest} of SHA256SUMS."""
    out = {}
    with open(regular(os.path.join(directory, SUMS)), encoding="ascii") as f:
        for line in f.read().splitlines():
            m = SUMS_LINE.fullmatch(line)
            if not m or m.group(2) in out or m.group(2) == SUMS:
                raise Refused(f"{SUMS}: bad line {line!r}")
            out[m.group(2)] = m.group(1)
    return out


def verify(directory, version, commit):
    """Refuse unless directory is one complete release set. Returns its names."""
    check_version(version)
    check_commit(commit)
    sums = read_sums(directory)
    present = set(os.listdir(directory)) - {SUMS}
    if present != set(sums):
        raise Refused(f"{SUMS} and the files differ: {' '.join(sorted(present ^ set(sums)))}")
    for n, want in sorted(sums.items()):
        if digest(regular(os.path.join(directory, n))) != want:
            raise Refused(f"{n} does not match {SUMS}")
    tool = re.compile(rf"(tfwctl|tfwprov)-{re.escape(version)}-[a-z0-9]+-[a-z0-9]+(\.exe)?")
    rows = {n[:-len(".json")] for n in sums if n.endswith(".json")}
    images = {r + ext for r in rows for ext in (".bin", ".hex", ".json")}
    tools = {n for n in sums if tool.fullmatch(n)}
    extra = set(sums) - images - tools - {LICENSE}
    if extra:
        raise Refused(f"not a release file of {version}: {' '.join(sorted(extra))}")
    missing = images - set(sums)
    if missing or not rows or LICENSE not in sums or {n.split("-")[0] for n in tools} != {"tfwctl", "tfwprov"}:
        raise Refused(f"the release set is not complete: {' '.join(sorted(missing)) or 'no image, tool or licence'}")
    for r in sorted(rows):
        m = check_manifest(directory, r, version, commit)
        if sums[r + ".hex"] != m["hex_sha256"]:
            raise Refused(f"{r}.hex does not hash to the hex_sha256 of {r}.json")
    return sorted(sums) + [SUMS]


def check_output(out):
    """Refuse out unless it is absent, empty, or whole the set an earlier run
    wrote: exactly SHA256SUMS and the files it names, unchanged."""
    if not os.path.lexists(out):
        return
    if os.path.islink(out) or not os.path.isdir(out):
        raise Refused(f"{out} exists and is not a directory: remove it or name another directory")
    present = set(os.listdir(out))
    if not present:
        return
    if SUMS not in present:
        raise Refused(f"{out} exists and is not a release set: remove it or name another directory")
    sums = read_sums(out)
    other = sorted(n for n in present - {SUMS}
                   if n not in sums or digest(regular(os.path.join(out, n))) != sums[n])
    if other:
        raise Refused(f"{out} holds files that are not its release set's: {' '.join(other)}; "
                      "remove them or name another directory")


def clear_output(out):
    """Remove the set an earlier run wrote. A directory that is not one is kept."""
    check_output(out)
    if os.path.lexists(out):
        shutil.rmtree(out)


def assemble(a):
    """Write a.out: every row's image, HEX and manifest, every tool, the licence
    and SHA256SUMS. It appears complete or not at all."""
    check_version(a.version)
    check_commit(a.commit)
    rows = {}
    for r in a.rows:
        m = ROW.fullmatch(r)
        if not m or f"{m.group(1)}-{m.group(2)}" in rows:
            raise Refused(f"{r!r} is not a board:tier=directory row, or is named twice")
        rows[f"{m.group(1)}-{m.group(2)}"] = m.group(3).rstrip("/")
    sources = {}
    for name, directory in rows.items():
        manifest = check_manifest(a.rel_dir, name, a.version, a.commit)
        sources[name + ".bin"] = os.path.join(a.rel_dir, name + ".bin")
        sources[name + ".json"] = os.path.join(a.rel_dir, name + ".json")
        sources[name + ".hex"] = find_hex(directory, name, manifest["hex_sha256"])
    check_only(a.rel_dir, sources, "the provenance directory")
    tools = {}
    for platform in a.platforms:
        system, _, arch = platform.partition("/")
        for cmd in ("tfwctl", "tfwprov"):
            n = f"{cmd}-{a.version}-{system}-{arch}" + (".exe" if system == "windows" else "")
            tools[n] = regular(os.path.join(a.tools_dir, n))
    check_only(a.tools_dir, tools, "the tools directory")
    sources.update(tools)
    sources[LICENSE] = regular(a.license)

    out = os.path.abspath(a.out)
    clear_output(out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".release-assets-", dir=os.path.dirname(out)) as t:
        stage = os.path.join(t, "set")
        os.mkdir(stage)
        for n, src in sources.items():
            shutil.copyfile(src, os.path.join(stage, n))
            os.chmod(os.path.join(stage, n), 0o755 if n in tools else 0o644)
        write_sums(stage)
        names = verify(stage, a.version, a.commit)
        os.rename(stage, out)
    print(f"release-assets: {len(names)} files of {a.version} in {a.out}")


# --------------------------------------------------- the workflow's decisions

def git(repo, *args):
    return subprocess.run(["git", "-C", repo, *args], capture_output=True, text=True, check=False)


def tag_gate(repo, tag, main_ref):
    """(commit, version, pre-release) of a version tag whose commit is on main."""
    if not tag.startswith("v"):
        raise Refused(f"{tag!r} is not a version tag: vX.Y.Z, vX.Y.Z-alpha or vX.Y.Z-rc.N")
    version = check_version(tag[1:])
    r = git(repo, "rev-parse", "--verify", "--quiet", f"refs/tags/{tag}^{{commit}}")
    if r.returncode != 0:
        raise Refused(f"there is no tag {tag}")
    commit = check_commit(r.stdout.strip())
    r = git(repo, "merge-base", "--is-ancestor", commit, main_ref)
    if r.returncode == 1:
        raise Refused(f"{tag} is on {commit}, which is not on main")
    if r.returncode != 0:
        raise Refused(f"cannot tell whether {tag} is on main: {r.stderr.strip()}")
    return commit, version, "-" in version


def pages(answer, key=None):
    """The items of a forge answer: one page, or the list of pages `--slurp` makes."""
    if isinstance(answer, dict):
        answer = [answer]
    out = []
    for page in answer:
        if key is not None:
            page = page[key]
        out += page if isinstance(page, list) else [page]
    return out


def ci_gate(commit, runs):
    """Refuse unless the newest completed CI push run of main on commit succeeded."""
    check_commit(commit)
    done = [r for r in runs if r["head_sha"] == commit and r["event"] == "push"
            and r["head_branch"] == "main" and r["status"] == "completed"]
    if not done:
        raise Refused(f"no CI push run on main has completed for {commit}")
    newest = max(done, key=lambda r: (r["run_number"], r["run_attempt"]))
    if newest["conclusion"] != "success":
        raise Refused(f"the CI run on main for {commit} is not green: "
                      f"{newest['conclusion']} ({newest['html_url']})")
    return newest["html_url"]


def release_state(tag, releases):
    """The id of the tag's draft, None when the tag has no release."""
    found = [r for r in releases if r["tag_name"] == tag]
    for r in found:
        if not r["draft"]:
            raise Refused(f"{tag} has a public release already; it is not changed ({r['html_url']})")
    if len(found) > 1:
        raise Refused(f"{tag} has {len(found)} draft releases: delete all but one")
    return found[0]["id"] if found else None


def is_attached(directory, asset):
    """Whether asset is, whole, the file of its name in directory. The forge may
    give no digest; the size is then what is compared."""
    path = os.path.join(directory, asset["name"])
    return (os.path.isfile(path) and asset["state"] == "uploaded"
            and asset["size"] == os.path.getsize(path)
            and asset.get("digest") in (None, "sha256:" + digest(path)))


def plan(directory, assets):
    """The lines that make a draft's assets the files of directory."""
    good = {a["name"] for a in assets if is_attached(directory, a)}
    return ([f"delete {a['id']}" for a in assets if a["name"] not in good]
            + [f"upload {n}" for n in sorted([*read_sums(directory), SUMS]) if n not in good])


def attached(directory, assets):
    """Refuse unless the assets are SHA256SUMS and exactly the files it names."""
    want = {*read_sums(directory), SUMS}
    names = [a["name"] for a in assets]
    if sorted(names) != sorted(want):
        raise Refused(f"the attached files are not {SUMS}'s: {' '.join(sorted(set(names) ^ want))}")
    bad = sorted(a["name"] for a in assets if not is_attached(directory, a))
    if bad:
        raise Refused(f"attached, but not whole: {' '.join(bad)}")


def parser():
    p = argparse.ArgumentParser(prog="release_assets.py")
    sub = p.add_subparsers(dest="cmd", required=True)

    def command(name, *options):
        c = sub.add_parser(name)
        for o in options:
            c.add_argument(o, required=True)
        return c

    command("version").add_argument("version")
    command("output").add_argument("out")
    c = command("assemble", "--rel-dir", "--tools-dir", "--out", "--version",
                "--commit", "--license")
    c.add_argument("--platforms", required=True, type=str.split, help="os/arch, space separated")
    c.add_argument("rows", nargs="+", metavar="BOARD:TIER=DIR")
    command("verify", "--dir", "--version", "--commit")
    c = command("tag", "--tag")
    c.add_argument("--repo", default=".")
    c.add_argument("--main", default="refs/remotes/origin/main")
    command("ci", "--commit", "--runs")
    command("state", "--tag", "--releases")
    command("plan", "--dir", "--assets")
    command("attached", "--dir", "--assets")
    return p


def run(a):
    if a.cmd == "version":
        check_version(a.version)
    elif a.cmd == "output":
        check_output(os.path.abspath(a.out))
    elif a.cmd == "assemble":
        assemble(a)
    elif a.cmd == "verify":
        print(f"release-assets: {len(verify(a.dir, a.version, a.commit))} files, complete")
    elif a.cmd == "tag":
        commit, version, pre = tag_gate(a.repo, a.tag, a.main)
        print(f"commit={commit}\nversion={version}\nprerelease={str(pre).lower()}")
    elif a.cmd == "ci":
        print(f"release-assets: CI is green: {ci_gate(a.commit, pages(load_json(a.runs), 'workflow_runs'))}")
    elif a.cmd == "state":
        draft = release_state(a.tag, pages(load_json(a.releases)))
        if draft is not None:
            print(draft)
    elif a.cmd == "plan":
        for line in plan(a.dir, pages(load_json(a.assets))):
            print(line)
    elif a.cmd == "attached":
        attached(a.dir, pages(load_json(a.assets)))
        print("release-assets: every file is attached")


def main(argv):
    a = parser().parse_args(argv)
    try:
        run(a)
    except Refused as e:
        print(f"release-assets: REFUSED: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
