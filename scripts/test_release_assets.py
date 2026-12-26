#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# release_assets.py on small stand-in files and scratch repositories: no
# toolchain, no network, no forge.

import contextlib
import hashlib
import importlib.util
import io
import itertools
import json
import os
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("release_assets", os.path.join(HERE, "release_assets.py"))
ra = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(ra)

VERSION = "1.2.3-alpha"
COMMIT = "a" * 40
# The last row's default image has a feature its board turns on, which its directory names.
ROWS = {"alpha-board:soft": "soft", "alpha-board:none": "none", "beta:soft": "soft-eth"}
PLATFORMS = ["linux/amd64", "windows/amd64"]


def sha(data):
    return hashlib.sha256(data).hexdigest()


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def read(path):
    with open(path, "rb") as f:
        return f.read()


class Tree(unittest.TestCase):
    """What `make provenance` and the tool builds leave, as stand-in files."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = tmp.name
        self.build = os.path.join(self.root, "build")
        self.rel = os.path.join(self.build, "release")
        self.tools = os.path.join(self.build, "release-tools")
        self.out = os.path.join(self.build, "release-assets")
        self.license = os.path.join(self.root, "LICENSE")
        write(self.license, b"licence\n")
        for row, directory in ROWS.items():
            self.image(*row.split(":"), directory)
        write(os.path.join(self.rel, ".beta-soft.lock"), b"")
        for name in ("linux-amd64", "windows-amd64.exe"):
            for tool in ("tfwctl", "tfwprov"):
                write(os.path.join(self.tools, f"{tool}-{VERSION}-{name}"), f"{tool} {name}".encode())

    def image(self, board, tier, directory, /, **fields):
        """A row's .bin and manifest, and its HEX in build/board/directory."""
        name = f"{board}-{tier}"
        image, text = f"image {name}".encode(), f"hex {name} {directory}".encode()
        manifest = {"board": board, "crypto_tier": tier, "version": VERSION, "source_commit": COMMIT,
                    "image_len": len(image), "fwhash_sha256": sha(image), "hex_sha256": sha(text), **fields}
        write(os.path.join(self.rel, name + ".bin"), image)
        write(os.path.join(self.rel, name + ".json"), json.dumps(manifest).encode())
        write(os.path.join(self.build, board, directory, "trusted-firmware.hex"), text)

    def run_cmd(self, *argv):
        """(status, stdout, stderr) of the command line."""
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            status = ra.main(list(argv))
        return status, out.getvalue(), err.getvalue()

    def row(self, row, directory):
        return f"{row}={os.path.join(self.build, row.split(':')[0], directory)}"

    def assemble(self, version=VERSION, commit=COMMIT, rows=None):
        return self.run_cmd(
            "assemble", "--rel-dir", self.rel, "--tools-dir", self.tools,
            "--out", self.out, "--version", version, "--commit", commit, "--license", self.license,
            "--platforms", " ".join(PLATFORMS), *(itertools.starmap(self.row, ROWS.items()) if rows is None else rows))

    def refused(self, result, reason):
        status, _, err = result
        self.assertEqual(status, 1, err)
        self.assertIn("REFUSED", err)
        self.assertIn(reason, err)

    def assemble_refused(self, reason, **kw):
        self.refused(self.assemble(**kw), reason)
        self.assertFalse(os.path.exists(self.out), "a refused run left an output directory")
        self.assertEqual([n for n in os.listdir(self.build) if n.startswith(".release-assets-")], [])

    def complete(self):
        status, _, err = self.assemble()
        self.assertEqual(status, 0, err)
        return self.out


class AssembleTest(Tree):
    def test_complete_set(self):
        out = self.complete()
        want = {"LICENSE", "SHA256SUMS"}
        for row in ROWS:
            want |= {row.replace(":", "-") + ext for ext in (".bin", ".hex", ".json")}
        for tool in ("tfwctl", "tfwprov"):
            want |= {f"{tool}-{VERSION}-linux-amd64", f"{tool}-{VERSION}-windows-amd64.exe"}
        self.assertEqual(set(os.listdir(out)), want)
        sums = dict(reversed(line.split("  ")) for line in
                    read(os.path.join(out, "SHA256SUMS")).decode().splitlines())
        self.assertEqual(sums, {n: sha(read(os.path.join(out, n))) for n in want - {"SHA256SUMS"}})
        self.assertEqual(self.run_cmd("verify", "--dir", out, "--version", VERSION, "--commit", COMMIT)[0], 0)

    def test_run_again_replaces_its_own_set(self):
        first = read(os.path.join(self.complete(), "SHA256SUMS"))
        self.assertEqual(read(os.path.join(self.complete(), "SHA256SUMS")), first)

    def test_keeps_a_directory_that_is_not_a_set(self):
        kept = os.path.join(self.out, "notes")
        write(kept, b"mine")
        self.refused(self.assemble(), "is not a release set")
        self.assertEqual(read(kept), b"mine")

    def test_keeps_a_file_it_did_not_write(self):
        out = self.complete()
        for name in ("notes", "LICENSE"):
            with self.subTest(name):
                kept = os.path.join(out, name)
                before = read(kept) if os.path.exists(kept) else None
                write(kept, b"mine")
                self.refused(self.assemble(), f"holds files that are not its release set's: {name};")
                self.refused(self.run_cmd("output", out), name)
                self.assertEqual(read(kept), b"mine")
                if before is None:
                    os.remove(kept)
                else:
                    write(kept, before)

    def test_output_that_can_be_written(self):
        self.assertEqual(self.run_cmd("output", self.out)[0], 0)
        os.makedirs(self.out)
        self.assertEqual(self.run_cmd("output", self.out)[0], 0)
        self.complete()
        self.assertEqual(self.run_cmd("output", self.out)[0], 0)
        self.assertTrue(os.path.exists(os.path.join(self.out, "SHA256SUMS")), "output changed the directory")

    def test_output_that_is_not_a_directory(self):
        write(self.out, b"mine")
        self.refused(self.run_cmd("output", self.out), "is not a directory")

    def test_missing_manifest(self):
        os.remove(os.path.join(self.rel, "beta-soft.json"))
        self.assemble_refused("beta-soft.json is missing")

    def test_image_is_not_the_measured_one(self):
        write(os.path.join(self.rel, "beta-soft.bin"), b"image beta-sofT")
        self.assemble_refused("beta-soft.bin is not the image")

    def test_hex_is_not_the_hashed_one(self):
        write(os.path.join(self.build, "beta", "soft-eth", "trusted-firmware.hex"), b"another build")
        self.assemble_refused("does not hash to the hex_sha256")

    def test_missing_hex(self):
        os.remove(os.path.join(self.build, "beta", "soft-eth", "trusted-firmware.hex"))
        self.assemble_refused("trusted-firmware.hex is missing")

    def test_provisioning_image(self):
        # A PROVISION=1 build writes its HEX to a directory of its own and its
        # provenance over the production image's: here with the production HEX
        # still in place, then without it, then with that directory as the row's.
        self.image("beta", "soft", "soft-prov-eth")
        self.assemble_refused("is a provisioning image")
        os.remove(os.path.join(self.build, "beta", "soft-eth", "trusted-firmware.hex"))
        self.assemble_refused("is a provisioning image")
        self.assemble_refused("is a provisioning image", rows=[self.row("beta:soft", "soft-prov-eth")])

    def test_unexpected_file(self):
        extra = os.path.join(self.rel, "gamma-soft.bin")
        write(extra, b"left over")
        self.assemble_refused("unexpected in the provenance directory")
        os.remove(extra)
        write(os.path.join(self.tools, "tfwctl-0.0.1-linux-amd64"), b"left over")
        self.assemble_refused("unexpected in the tools directory")

    def test_missing_tool(self):
        os.remove(os.path.join(self.tools, f"tfwprov-{VERSION}-linux-amd64"))
        self.assemble_refused("is missing")

    def test_manifest_of_another_build(self):
        for field, value in (("version", "1.2.2"), ("source_commit", "b" * 40), ("board", "gamma")):
            with self.subTest(field):
                self.image("beta", "soft", "soft-eth", **{field: value})
                self.assemble_refused("beta-soft.json")

    def test_symbolic_link(self):
        path = os.path.join(self.rel, "beta-soft.bin")
        os.rename(path, os.path.join(self.root, "elsewhere"))
        os.symlink(os.path.join(self.root, "elsewhere"), path)
        self.assemble_refused("is not a regular file")

    def test_bad_arguments(self):
        self.assemble_refused("is not a release version", version="1.2")
        self.assemble_refused("is not a full commit id", commit="abc123")
        self.assemble_refused("named twice", rows=[self.row("beta:soft", "soft-eth")] * 2)
        for row in ("../beta:soft=x", "beta:soft", "beta:soft="):
            self.assemble_refused("is not a board:tier=directory row", rows=[row])


class VersionTest(Tree):
    def test_versions(self):
        for good in ("0.5.1", "1.0.0", "10.20.30-alpha", "1.0.0-rc.1", "1.0.0-rc.12"):
            self.assertEqual(self.run_cmd("version", good)[0], 0, good)
        for bad in ("", "v1.0.0", "1.0", "01.0.0", "1.0.0-beta", "1.0.0-alpha.1", "1.0.0-rc", "1.0.0-rc.0",
                    "1.0.0+x", "1.0.0\n", "1.0.0 ", "1.0.0/..", "$(id)"):
            self.refused(self.run_cmd("version", bad), "is not a release version")


class VerifyTest(Tree):
    def verify(self, version=VERSION, commit=COMMIT):
        return self.run_cmd("verify", "--dir", self.out, "--version", version, "--commit", commit)

    def test_changed_missing_and_added_files(self):
        path = os.path.join(self.complete(), "beta-soft.bin")
        write(path, b"image beta-sofT")
        self.refused(self.verify(), "does not match SHA256SUMS")
        os.remove(path)
        self.refused(self.verify(), "SHA256SUMS and the files differ: beta-soft.bin")
        self.complete()
        write(os.path.join(self.out, "extra"), b"")
        self.refused(self.verify(), "SHA256SUMS and the files differ: extra")

    def test_a_hashed_file_that_is_not_a_release_file(self):
        self.complete()
        write(os.path.join(self.out, "beta-soft.elf"), b"elf")
        os.remove(os.path.join(self.out, "SHA256SUMS"))
        ra.write_sums(self.out)
        self.refused(self.verify(), "not a release file")

    def test_a_set_without_a_hex(self):
        self.complete()
        os.remove(os.path.join(self.out, "beta-soft.hex"))
        os.remove(os.path.join(self.out, "SHA256SUMS"))
        ra.write_sums(self.out)
        self.refused(self.verify(), "not complete: beta-soft.hex")

    def test_another_version_or_commit(self):
        self.complete()
        self.refused(self.verify(version="1.2.4"), "not a release file of 1.2.4")
        self.refused(self.verify(commit="b" * 40), "source_commit")

    def test_a_path_in_the_sums(self):
        self.complete()
        write(os.path.join(self.out, "SHA256SUMS"), f"{sha(b'')}  ../LICENSE\n".encode())
        self.refused(self.verify(), "bad line")


class TagTest(Tree):
    def setUp(self):
        super().setUp()
        self.repo = os.path.join(self.root, "repo")
        os.mkdir(self.repo)
        self.git("init", "-q", "-b", "main")
        self.main = self.commit("on main")
        self.git("checkout", "-q", "-b", "side")
        self.side = self.commit("not on main")

    def git(self, *args):
        env = {**os.environ, "GIT_CONFIG_GLOBAL": os.devnull, "GIT_CONFIG_NOSYSTEM": "1"}
        return subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@example.com", *args],
                              cwd=self.repo, env=env, check=True, capture_output=True, text=True).stdout.strip()

    def commit(self, text):
        self.git("commit", "-q", "--allow-empty", "-m", text)
        return self.git("rev-parse", "HEAD")

    def tag(self, tag):
        return self.run_cmd("tag", "--tag", tag, "--repo", self.repo, "--main", "main")

    def test_a_tag_on_main(self):
        for tag, pre in (("v1.0.0", "false"), ("v1.0.1-alpha", "true"), ("v1.0.0-rc.2", "true")):
            self.git("tag", "-a", "-m", tag, tag, self.main)
            status, out, err = self.tag(tag)
            self.assertEqual(status, 0, err)
            self.assertEqual(out, f"commit={self.main}\nversion={tag[1:]}\nprerelease={pre}\n")

    def test_refusals(self):
        self.git("tag", "v2.0.0", self.side)
        self.refused(self.tag("v2.0.0"), "is not on main")
        self.refused(self.tag("v3.0.0"), "there is no tag v3.0.0")
        self.refused(self.tag("sdk/go/v1.0.0"), "is not a version tag")
        self.refused(self.tag("v1.0.0;id"), "is not a release version")


class CITest(Tree):
    def ci(self, *runs):
        path = os.path.join(self.root, "runs.json")
        # Two pages, as `gh api --paginate --slurp` gives them.
        write(path, json.dumps([{"workflow_runs": list(runs)}, {"workflow_runs": []}]).encode())
        return self.run_cmd("ci", "--commit", COMMIT, "--runs", path)

    @staticmethod
    def ci_run(number, conclusion="success", **fields):
        return {"head_sha": COMMIT, "event": "push", "head_branch": "main", "status": "completed",
                "run_number": number, "run_attempt": 1, "conclusion": conclusion,
                "html_url": f"https://example.com/runs/{number}", **fields}

    def test_the_newest_completed_run_decides(self):
        self.assertEqual(self.ci(self.ci_run(1, "failure"), self.ci_run(2))[0], 0)
        self.refused(self.ci(self.ci_run(2, "failure"), self.ci_run(1)), "is not green: failure")
        self.assertEqual(self.ci(self.ci_run(1), self.ci_run(2, None, status="in_progress"))[0], 0)
        for conclusion in ("cancelled", "skipped", "timed_out", "neutral"):
            self.refused(self.ci(self.ci_run(1, conclusion)), "is not green")

    def test_no_run_that_counts(self):
        self.refused(self.ci(), "no CI push run on main has completed")
        for field, value in (("head_sha", "b" * 40), ("event", "pull_request"),
                             ("head_branch", "side"), ("status", "queued")):
            self.refused(self.ci(self.ci_run(1, **{field: value})), "no CI push run on main has completed")


class ForgeTest(Tree):
    def answer(self, value):
        path = os.path.join(self.root, "answer.json")
        write(path, json.dumps(value).encode())
        return path

    def state(self, *releases):
        return self.run_cmd("state", "--tag", "v1.0.0", "--releases", self.answer([list(releases), []]))

    @staticmethod
    def release(number, draft, tag="v1.0.0"):
        return {"id": number, "draft": draft, "tag_name": tag, "html_url": f"https://example.com/{number}"}

    def test_release_state(self):
        other = self.release(7, False, "v0.9.0")
        self.assertEqual(self.state()[:2], (0, ""))
        self.assertEqual(self.state(other)[:2], (0, ""))
        self.assertEqual(self.state(other, self.release(8, True))[:2], (0, "8\n"))
        self.refused(self.state(self.release(8, False)), "has a public release already")
        self.refused(self.state(self.release(8, True), self.release(9, False)), "has a public release already")
        self.refused(self.state(self.release(8, True), self.release(9, True)), "2 draft releases")

    def assets(self):
        """What the forge lists when every file is attached whole."""
        return [{"id": i, "name": n, "state": "uploaded", "size": os.path.getsize(os.path.join(self.out, n)),
                 "digest": "sha256:" + sha(read(os.path.join(self.out, n)))}
                for i, n in enumerate(sorted(os.listdir(self.out)), 1)]

    def plan(self, assets):
        status, out, err = self.run_cmd("plan", "--dir", self.out, "--assets", self.answer([assets]))
        self.assertEqual(status, 0, err)
        return out.splitlines()

    def attached(self, assets):
        return self.run_cmd("attached", "--dir", self.out, "--assets", self.answer([assets]))

    def test_complete_draft(self):
        self.complete()
        assets = self.assets()
        self.assertEqual(self.plan(assets), [])
        self.assertEqual(self.attached(assets)[0], 0)
        for a in assets:
            a["digest"] = None
        self.assertEqual(self.attached(assets)[0], 0)

    def test_empty_draft(self):
        self.complete()
        self.assertEqual(self.plan([]), [f"upload {n}" for n in sorted(os.listdir(self.out))])
        self.refused(self.attached([]), "the attached files are not")

    def test_half_filled_draft(self):
        self.complete()
        assets = self.assets()
        missing, half, stale, digest = assets.pop(), assets[0], assets[1], assets[2]
        half["state"] = "starter"
        stale["name"] = "old-file"
        digest["digest"] = "sha256:" + "0" * 64
        names = sorted(os.listdir(self.out))
        self.assertEqual(self.plan(assets), ["delete 1", "delete 2", "delete 3"]
                         + [f"upload {n}" for n in sorted([missing["name"], *names[:3]])])
        self.refused(self.attached(assets), "the attached files are not")

    def test_attached_but_not_whole(self):
        self.complete()
        for field, value in (("state", "starter"), ("size", 0), ("digest", "sha256:" + "0" * 64)):
            assets = self.assets()
            assets[0][field] = value
            self.refused(self.attached(assets), "not whole: " + assets[0]["name"])


if __name__ == "__main__":
    unittest.main()
