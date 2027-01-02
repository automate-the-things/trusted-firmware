# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Tests for the share `make optee-run` mounts (make scripts-test).

The build a run may start removes OPTEE_ROOT when the stack key changed, so a
share of the caller's inside it is refused before that build. A stub that only
records its arguments stands for the build and for upstream's make: nothing is
fetched, built or booted, and every path is in the test's own directory."""

import os
import shlex
import shutil
import subprocess
import tempfile
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

REFUSAL = "a stack rebuild removes"


class OpteeShare(unittest.TestCase):

    def setUp(self):
        self.tmp = os.path.realpath(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.tmp)
        self.cache = os.path.join(self.tmp, "cache")
        self.log = os.path.join(self.tmp, "calls")
        self.stub = os.path.join(self.tmp, "stub.sh")
        with open(self.stub, "w", encoding="utf-8") as f:
            f.write(f"printf '%s\\n' \"$@\" >> {shlex.quote(self.log)}\n")
        self.root = self.make("--eval", "tfw-print: ; @echo $(OPTEE_ROOT)", "tfw-print")[1].strip()
        self.assertTrue(self.root.startswith(self.cache + os.sep), self.root)

    def make(self, *args, cache=None):
        """Run make over the test's cache; return (rc, stdout + stderr)."""
        p = subprocess.run(
            ["make", "-s", "--no-print-directory", "OPTEE_CACHE=" + (cache or self.cache), *args],
            cwd=REPO, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, check=False)
        return p.returncode, p.stdout

    def run_share(self, share, cache=None):
        """optee-run with the stub for both makes; return (rc, output, the stub's arguments)."""
        stub = "sh " + self.stub
        rc, out = self.make("optee-run", "OPTEE_GUEST_CMD=true", "OPTEE_SHARE=" + share,
                            "MAKE=" + stub, "OPTEE_MAKE=" + stub, cache=cache)
        calls = []
        if os.path.exists(self.log):
            with open(self.log, encoding="utf-8") as f:
                calls = f.read().splitlines()
        return rc, out, calls

    def assert_refused(self, share, cache=None):
        rc, out, calls = self.run_share(share, cache)
        self.assertNotEqual(rc, 0, out)
        self.assertIn("OPTEE_SHARE=" + share + " ", out)
        self.assertIn(REFUSAL, out)
        self.assertEqual(calls, [], "a refused share reached the build")

    def assert_accepted(self, share, mounted):
        # The run ends after the share is handed over: there is no stack to boot.
        _, out, calls = self.run_share(share)
        self.assertNotIn(REFUSAL, out)
        self.assertIn("optee-qemu", calls)
        self.assertIn("QEMU_VIRTFS_HOST_DIR=" + mounted, calls)

    def directory(self, *parts):
        path = os.path.join(*parts)
        os.makedirs(path)
        return path

    def test_a_share_inside_the_stack_is_refused(self):
        self.assert_refused(self.directory(self.root, "mine", "deep"))

    def test_the_stack_itself_is_refused(self):
        self.assert_refused(self.directory(self.root))

    def test_a_relative_path_into_the_stack_is_refused(self):
        self.assert_refused(os.path.relpath(self.directory(self.root, "mine"), REPO))

    def test_a_link_into_the_stack_is_refused(self):
        link = os.path.join(self.tmp, "link")
        os.symlink(self.directory(self.root, "mine"), link)
        self.assert_refused(link)

    def test_a_share_inside_a_stack_reached_through_a_link_is_refused(self):
        share = self.directory(self.root, "mine")
        link = os.path.join(self.tmp, "cache-link")
        os.symlink(self.cache, link)
        self.assert_refused(share, cache=link)

    def test_a_stack_path_is_no_pattern(self):
        cache = os.path.join(self.tmp, "c[a]*'x")
        root = os.path.join(cache, os.path.relpath(self.root, self.cache))
        self.assert_refused(self.directory(root, "mine"), cache=cache)

    def test_a_sibling_whose_name_starts_with_the_stacks_is_accepted(self):
        share = self.directory(self.root + "-share")
        self.assert_accepted(share, share)

    def test_no_share_is_the_stacks_own(self):
        self.assert_accepted("", os.path.join(self.root, "share"))


if __name__ == "__main__":
    unittest.main()
