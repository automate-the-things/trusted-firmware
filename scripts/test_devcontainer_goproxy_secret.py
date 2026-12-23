# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""The module proxy reaches the image builds as a BuildKit secret only.

BuildKit records a build argument in the history entry of every RUN in its
scope, so a runner's module proxy passed as `--build-arg GO_BUILD_PROXY` would
stay in the toolchain and integration images (handbook devcontainer.md
section 4). mk/docker.mk writes GO_BUILD_PROXY to a private temporary file for
each build and passes it as the `goproxy` secret. These drive every
docker-build-* rule through make with DOCKER set to a stub, so no daemon is
needed, and prove:

    G1  the goproxy secret file carries the GO_BUILD_PROXY value
    G2  no docker argument carries the value or a GO_BUILD_PROXY build arg
    G3  the secret file is gone once make returns
    G4  the Dockerfile declares no GO_BUILD_PROXY ARG and no GOPROXY from it
"""

import os
import re
import stat
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
DOCKERFILE = os.path.join(ROOT, "build", "docker", "devcontainer", "Dockerfile")
PROXY = "http://module-cache.invalid:3000|https://proxy.golang.org"
RULES = ("docker-build-toolchain", "docker-build-esp32",
         "docker-build-optee", "docker-build-it")

# The stub logs each call's arguments one per line, a blank line after each
# call, and on `build` copies the goproxy secret to $STUB_LOG.goproxy.
# `image inspect` fails, so docker-build-it builds; every other call passes.
STUB = """#!/bin/sh
for a in "$@"; do printf '%s\\n' "$a"; done >>"$STUB_LOG"
echo >>"$STUB_LOG"
case $1 in
  image) [ "$2" = inspect ] && exit 1; exit 0 ;;
  build)
    for a in "$@"; do
      case $a in id=goproxy,src=*) cat "${a#id=goproxy,src=}" >"$STUB_LOG.goproxy" ;; esac
    done ;;
esac
exit 0
"""


class GoproxySecret(unittest.TestCase):
    def build(self, rule, tmp, proxy):
        stub = os.path.join(tmp, "docker")
        with open(stub, "w") as f:
            f.write(STUB)
        os.chmod(stub, stat.S_IRWXU)
        log = os.path.join(tmp, "calls")
        env = dict(os.environ, STUB_LOG=log, TMPDIR=tmp)
        env.pop("GO_BUILD_PROXY", None)
        args = ["make", "--no-print-directory", "-C", ROOT, rule,
                "DOCKER=" + stub, "IMAGE_BUILD_ID=goproxy-test"]
        if proxy is not None:
            args.append("GO_BUILD_PROXY=" + proxy)
        r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=120)
        self.assertEqual(r.returncode, 0, r.stderr)
        with open(log) as f:
            calls = [c.split("\n") for c in f.read().split("\n\n") if c]
        builds = [c for c in calls if c and c[0] == "build"]
        self.assertEqual(len(builds), 1, calls)
        secret = os.path.join(tmp, "calls.goproxy")
        self.assertTrue(os.path.exists(secret), "%s passed no goproxy secret" % rule)
        with open(secret) as f:
            return builds[0], f.read()

    def test_each_rule_passes_the_proxy_as_a_secret_only(self):
        for rule in RULES:
            with self.subTest(rule=rule), tempfile.TemporaryDirectory() as tmp:
                argv, value = self.build(rule, tmp, PROXY)
                # G1
                self.assertEqual(value, PROXY)
                # G2
                for a in argv:
                    self.assertNotIn("module-cache.invalid", a)
                    self.assertNotIn("GO_BUILD_PROXY", a)
                src = [a for a in argv if a.startswith("id=goproxy,src=")]
                self.assertEqual(len(src), 1, argv)
                self.assertEqual(argv[argv.index(src[0]) - 1], "--secret")
                # G3
                path = src[0][len("id=goproxy,src="):]
                self.assertTrue(path.startswith(tmp), path)
                self.assertFalse(os.path.exists(path), "%s outlived the build" % path)

    def test_an_unset_proxy_passes_an_empty_secret(self):
        with tempfile.TemporaryDirectory() as tmp:
            _, value = self.build("docker-build-toolchain", tmp, None)
            self.assertEqual(value, "")

    def test_the_dockerfile_takes_no_proxy_argument(self):
        # G4: the fetches read /run/secrets/goproxy; GOPROXY=off stays after them.
        with open(DOCKERFILE) as f:
            text = f.read()
        self.assertIsNone(re.search(r"(?m)^\s*ARG\s+GO_BUILD_PROXY\b", text))
        self.assertNotIn("GOPROXY=${GO_BUILD_PROXY}", text)
        self.assertIn("--mount=type=secret,id=goproxy", text)


if __name__ == "__main__":
    unittest.main()
