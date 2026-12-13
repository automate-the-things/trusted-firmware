# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""integration-test-boot-enrol (mk/boot.mk, #55) stays on the in-process
ACME server and reaps its listener when the harness fails (make scripts-test).

The recipe runs with MAKE pointed at a stub, so no firmware, simulator or Go
test runs: the stub records each sub-make's arguments, fails the harness at
once and keeps the hw-enroll listener (and a child of it) waiting, as a
listener in CONNECT_WAIT does."""

import os
import select
import subprocess
import sys
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)

SCRUB = ("MAKEFLAGS", "MAKELEVEL", "MFLAGS", "MAKEOVERRIDES", "BOARD", "CRYPTO", "ETH", "DEVICE")

STUB = """#!%s
import json, os, socket, subprocess, sys
out = os.environ["STUB_OUT"]
args = sys.argv[1:]
if "hw-enroll" in args:
    with open(os.path.join(out, "enrol.json"), "w") as f:
        json.dump({"args": args}, f)
    if os.environ.get("STUB_PUBLISH") != "1":
        sys.exit(4)  # a listener that fails before it binds: nothing published
    device = [a[len("DEVICE="):] for a in args if a.startswith("DEVICE=")][-1]
    host, port = device.rsplit(":", 1)
    ln = socket.socket()
    ln.bind((host, int(port)))  # port 0: the kernel picks, as net.Listen does
    ln.listen(1)
    bound = ln.getsockname()[1]
    ready = [a[len("LISTEN_READY="):] for a in args if a.startswith("LISTEN_READY=")][-1]
    with open(ready, "w") as f:
        f.write("%%d\\n" %% bound)
    child = subprocess.Popen(["sleep", "300"])
    with open(os.path.join(out, "enrol.json"), "w") as f:
        json.dump({"args": args, "child": child.pid, "bound": bound}, f)
    with open(os.path.join(out, "started"), "w") as f:  # the FIFO: wakes the harness stub
        f.write("1")
    child.wait()
    sys.exit(0)
if "boot-harness-run" in args:
    with open(os.path.join(out, "peer"), "w") as f:
        f.write(os.environ.get("TFW_SIMAVR_NET_PEER", ""))
    with open(os.path.join(out, "started")) as f:  # blocks until the listener stub is up
        f.read()
    sys.exit(3)
sys.exit(0)
"""


def exits_within(pid, seconds):
    """1 when pid has exited (a zombie counts) within seconds: a pidfd turns
    readable at the exit, so this waits on the event, not the clock."""
    try:
        fd = os.pidfd_open(pid)
    except ProcessLookupError:
        return True
    try:
        return bool(select.select([fd], [], [], seconds)[0])
    finally:
        os.close(fd)


def run_recipe(tmp, publish, timeout):
    """Runs integration-test-boot-enrol with MAKE pointed at the stub, in a
    bench environment that names an external ACME server and a device."""
    stub = os.path.join(tmp, "make-stub")
    with open(stub, "w") as f:
        f.write(STUB % sys.executable)
    os.chmod(stub, 0o755)
    env = {k: v for k, v in os.environ.items() if k not in SCRUB}
    os.mkfifo(os.path.join(tmp, "started"))
    env.update(STUB_OUT=tmp, STUB_PUBLISH="1" if publish else "0",
               ACME_DIRECTORY="https://acme.example.invalid/directory",
               ACME_ROOTS="/nonexistent/roots.pem", DEVICEID="04" + "11" * 64)
    # BOOT_ENROL_PORT is no setting (Codex round 2): a caller's value must
    # not reach either side.
    return subprocess.run(["make", "--no-print-directory", "integration-test-boot-enrol",
                           "MAKE=" + stub, "BUILD_DIR=" + os.path.join(tmp, "build"),
                           "BOOT_ENROL_PORT=1"],
                          cwd=REPO, env=env, capture_output=True, text=True, timeout=timeout)


class TestBootEnrolTarget(unittest.TestCase):
    def test_external_acme_never_reached_and_listener_reaped(self):
        import json
        with tempfile.TemporaryDirectory() as tmp:
            began = time.monotonic()
            try:
                run = run_recipe(tmp, publish=True, timeout=60)
            except subprocess.TimeoutExpired:
                self.fail("the recipe waited on the listener after the harness failed")
            took = time.monotonic() - began
            self.assertNotEqual(0, run.returncode, run.stdout + run.stderr)
            self.assertIn("harness rc=3", run.stdout)
            self.assertLess(took, 30, "the listener was not killed on harness failure")
            with open(os.path.join(tmp, "enrol.json")) as f:
                enrol = json.load(f)
            args = enrol["args"]
            for empty in ("ACME_DIRECTORY=", "ACME_ROOTS=", "DEVICEID="):
                self.assertIn(empty, args)
            # The listener binds port 0 itself (Codex round 3): no port is
            # picked, released and handed over before it listens.
            self.assertEqual(["DEVICE=127.0.0.1:0"], [a for a in args if a.startswith("DEVICE=")])
            self.assertTrue([a for a in args if a.startswith("LISTEN_READY=") and len(a) > len("LISTEN_READY=")],
                            "hw-enroll was given no readiness file: %r" % args)
            with open(os.path.join(tmp, "peer")) as f:
                peer = f.read()
            self.assertEqual(str(enrol["bound"]), peer, "the harness was not given the port the listener bound")
            self.assertTrue(exits_within(enrol["child"], 5), "the listener's child survived")

    def test_listener_that_never_publishes_fails_the_recipe_at_once(self):
        import json
        with tempfile.TemporaryDirectory() as tmp:
            began = time.monotonic()
            try:
                run = run_recipe(tmp, publish=False, timeout=30)
            except subprocess.TimeoutExpired:
                self.fail("the recipe hung on a listener that exited before it published its port")
            took = time.monotonic() - began
            self.assertNotEqual(0, run.returncode, run.stdout + run.stderr)
            self.assertIn("before it published its port", run.stdout)
            self.assertIn("rc=4", run.stdout)
            self.assertLess(took, 10, "the recipe did not fail promptly")
            self.assertFalse(os.path.exists(os.path.join(tmp, "peer")), "the harness ran with no port")
            with open(os.path.join(tmp, "enrol.json")) as f:
                self.assertIn("DEVICE=127.0.0.1:0", json.load(f)["args"])


class TestP256StagesSettings(unittest.TestCase):
    def test_no_caller_threshold_reaches_the_probe(self):
        """p256-stages-exec runs the probe with no caller-chosen pass/fail
        threshold: P256_STAGES_LIMIT_MS is gone, and the run's only bound is
        the harness's own cycle cap."""
        env = {k: v for k, v in os.environ.items() if k not in SCRUB}
        with tempfile.TemporaryDirectory() as tmp:
            run = subprocess.run(["make", "-n", "--no-print-directory", "BOARD=atmega2560",
                                  "p256-stages-exec", "P256_STAGES_LIMIT_MS=98765",
                                  "BUILD_DIR=" + os.path.join(tmp, "build")],
                                 cwd=REPO, env=env, capture_output=True, text=True, timeout=60)
        self.assertEqual(0, run.returncode, run.stdout + run.stderr)
        line = [ln for ln in run.stdout.splitlines() if "p256_stages_harness " in ln and "p256_stages.elf" in ln]
        self.assertTrue(line, run.stdout)
        self.assertNotIn("98765", line[-1])
        self.assertTrue(line[-1].rstrip().endswith("p256_stages.elf"), line[-1])


class TestBootHarnessLauncher(unittest.TestCase):
    def test_absolute_build_dir_runs_the_built_harness(self):
        """boot-harness-run and boot-release-image-run call the harness at
        $(BOOT_INT_DIR) as made: with an absolute BUILD_DIR a "./" prefix
        names a path under the repository that was never built (Codex round 3)."""
        env = {k: v for k, v in os.environ.items() if k not in SCRUB}
        with tempfile.TemporaryDirectory() as tmp:
            build = os.path.join(tmp, "build")
            for goal in ("boot-harness-run", "boot-release-image-run"):
                run = subprocess.run(["make", "-n", "--no-print-directory", "BOARD=atmega2560", goal,
                                      "BOOT_TIER=soft", "BOOT_MEASURE=soft", "BOOT_SIG=p256-soft",
                                      "BOOT_OTA=0", "BOOT_STORE=0", "ETH=0", "CRYPTO=soft",
                                      "BUILD_DIR=" + build,
                                      # The images are not this test's: taken as made, never rebuilt.
                                      "BOOT_TARGET=" + os.path.join(tmp, "boot"), "TARGET=" + os.path.join(tmp, "app"),
                                      "-o", os.path.join(tmp, "boot.elf"), "-o", os.path.join(tmp, "app.elf")],
                                     cwd=REPO, env=env, capture_output=True, text=True, timeout=60)
                self.assertEqual(0, run.returncode, run.stdout + run.stderr)
                harness = os.path.join(build, "integration", "atmega2560", "boot_harness")
                runs = [ln.strip() for ln in run.stdout.splitlines() if ln.strip().split(" ", 1)[0].endswith("/boot_harness")]
                self.assertTrue(runs, "%s: no harness run in\n%s" % (goal, run.stdout))
                for ln in runs:
                    self.assertEqual(harness, ln.split(" ", 1)[0], goal + ": " + ln)
                    self.assertTrue(os.path.isabs(ln.split(" ", 1)[0]))


if __name__ == "__main__":
    unittest.main()
