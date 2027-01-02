# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# deps-check.py's retry of a transient upstream failure, through a fake runner
# and opener, its 7-day grace for a Go module release, and its check of the
# esp32 image's base: no network, no sleep.

import datetime
import http.client
import importlib.util
import io
import json
import os
import subprocess
import tempfile
import unittest
import urllib.error
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location(
    "deps_check", os.environ.get("DEPS_CHECK_SCRIPT", os.path.join(HERE, "deps-check.py")))
dc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(dc)
# The script's own list: ToolchainRun empties it, for a run that reads no Dockerfile.
DOCKERFILE_PINS = dc.DOCKERFILE_PINS

LS_REMOTE = ["git", "ls-remote", "--tags", "--refs", "https://go.googlesource.com/vuln"]
ERR_503 = ("fatal: unable to access 'https://go.googlesource.com/vuln/': "
           "The requested URL returned error: 503")
ERR_404 = ("fatal: unable to access 'https://go.googlesource.com/nope/': "
           "The requested URL returned error: 404")
TAGS = "abc\trefs/tags/v1.1.4\ndef\trefs/tags/v1.2.0\n"


def done(rc, stdout="", stderr=""):
    return subprocess.CompletedProcess(LS_REMOTE, rc, stdout, stderr)


def http_error(code):
    return urllib.error.HTTPError("https://go.dev/VERSION?m=text", code, "status", {}, io.BytesIO())


class Answer(io.BytesIO):
    headers = {}


class RunRetry(unittest.TestCase):
    def setUp(self):
        self.sleep = mock.patch.object(dc.time, "sleep").start()
        self.addCleanup(mock.patch.stopall)

    def runner(self, *answers):
        return mock.patch.object(dc.subprocess, "run", side_effect=list(answers)).start()

    def test_503_then_success_passes(self):
        r = self.runner(done(128, stderr=ERR_503), done(0, stdout=TAGS))
        self.assertEqual(dc.latest_tag(LS_REMOTE[-1], r"v(\d+)\.(\d+)\.(\d+)"), (1, 2, 0))
        self.assertEqual(r.call_count, 2)
        self.sleep.assert_called_once_with(dc.BACKOFF[0])

    def test_three_503s_fail_with_the_original_message(self):
        r = self.runner(*[done(128, stderr=ERR_503)] * 3)
        with self.assertRaises(dc.LookupFailed) as e:
            dc.latest_tag(LS_REMOTE[-1], r"v(\d+)\.(\d+)\.(\d+)")
        self.assertEqual(str(e.exception), f"{' '.join(LS_REMOTE)}: {ERR_503}")
        self.assertEqual(r.call_count, 3)
        self.assertEqual([c.args[0] for c in self.sleep.call_args_list], list(dc.BACKOFF))

    def test_404_fails_at_once(self):
        r = self.runner(done(128, stderr=ERR_404), done(0, stdout=TAGS))
        with self.assertRaises(dc.LookupFailed) as e:
            dc.latest_tag(LS_REMOTE[-1], r"v(\d+)\.(\d+)\.(\d+)")
        self.assertIn("error: 404", str(e.exception))
        self.assertEqual(r.call_count, 1)
        self.sleep.assert_not_called()

    def test_no_tag_matches_is_not_retried(self):
        r = self.runner(done(0, stdout=TAGS), done(0, stdout=TAGS))
        with self.assertRaisesRegex(dc.LookupFailed, "no tag matches"):
            dc.latest_tag(LS_REMOTE[-1], r"release-(\d+)")
        self.assertEqual(r.call_count, 1)

    def test_a_local_command_is_not_retried(self):
        r = self.runner(done(1, stderr=ERR_503), done(0))
        with self.assertRaises(dc.LookupFailed):
            dc.run(["go", "mod", "edit", "-json"])
        self.assertEqual(r.call_count, 1)

    def test_go_proxy_503_is_transient(self):
        self.assertTrue(dc.TRANSIENT.search(
            "go: example.com/m@v1.0.0: reading https://proxy.golang.org/example.com/m/@v/list: "
            "503 Service Unavailable"))
        self.assertFalse(dc.TRANSIENT.search(
            "go: reading https://proxy.golang.org/example.com/m/@v/list: 404 Not Found"))

    def test_the_bound_holds_every_attempt_and_pause(self):
        # Each attempt is given what is left of BOUND, never a fresh 600 s.
        clock = iter([0, 0, 599, 599])
        mock.patch.object(dc.time, "monotonic", side_effect=lambda: next(clock)).start()
        r = self.runner(done(128, stderr=ERR_503))
        with self.assertRaises(dc.LookupFailed):
            dc.run(LS_REMOTE, upstream=True)
        self.assertEqual(r.call_args.kwargs["timeout"], dc.BOUND)
        self.assertEqual(r.call_count, 1)
        self.sleep.assert_not_called()


class FetchRetry(unittest.TestCase):
    def setUp(self):
        self.sleep = mock.patch.object(dc.time, "sleep").start()
        self.addCleanup(mock.patch.stopall)

    def opener(self, *answers):
        return mock.patch.object(dc.urllib.request, "urlopen", side_effect=list(answers)).start()

    def test_503_then_success_passes(self):
        o = self.opener(http_error(503), Answer(b"go1.25.3\n"))
        body, _ = dc.fetch("https://go.dev/VERSION?m=text")
        self.assertEqual(body, "go1.25.3\n")
        self.assertEqual(o.call_count, 2)

    def test_three_503s_fail_with_the_original_message(self):
        o = self.opener(*[http_error(503) for _ in range(3)])
        with self.assertRaises(dc.LookupFailed) as e:
            dc.fetch("https://go.dev/VERSION?m=text")
        self.assertEqual(str(e.exception), "https://go.dev/VERSION?m=text: HTTP Error 503: status")
        self.assertEqual(o.call_count, 3)

    def test_429_and_connection_reset_are_retried(self):
        o = self.opener(http_error(429), ConnectionResetError(104, "reset"), Answer(b"ok"))
        self.assertEqual(dc.fetch("https://go.dev/VERSION?m=text")[0], "ok")
        self.assertEqual(o.call_count, 3)

    def test_an_answer_cut_short_is_retried(self):
        o = self.opener(http.client.IncompleteRead(b"go1"), Answer(b"ok"))
        self.assertEqual(dc.fetch("https://go.dev/VERSION?m=text")[0], "ok")
        self.assertEqual(o.call_count, 2)

    def test_an_answer_that_is_not_text_fails_at_once(self):
        o = self.opener(Answer(b"\xff\xfe"), Answer(b"ok"))
        with self.assertRaisesRegex(dc.LookupFailed, "not UTF-8 text"):
            dc.fetch("https://go.dev/VERSION?m=text")
        self.assertEqual(o.call_count, 1)

    def test_404_fails_at_once(self):
        o = self.opener(http_error(404), Answer(b"ok"))
        with self.assertRaisesRegex(dc.LookupFailed, "HTTP Error 404"):
            dc.fetch("https://go.dev/VERSION?m=text")
        self.assertEqual(o.call_count, 1)
        self.sleep.assert_not_called()


class DownloadRetry(unittest.TestCase):
    # What main's push run 54635 failed on, in sdk-lint (#103 had no retry there).
    TLS = ('go: github.com/stretchr/testify@v1.12.1: Get "https://proxy.golang.org/github.com/'
           'stretchr/testify/@v/v1.12.1.zip": net/http: TLS handshake timeout')
    GONE = "go: example.com/m@v1.0.0: reading https://proxy.golang.org/example.com/m/@v/v1.0.0.zip: 404 Not Found"

    def setUp(self):
        self.sleep = mock.patch.object(dc.time, "sleep").start()
        mock.patch("sys.stderr", new_callable=io.StringIO).start()
        self.addCleanup(mock.patch.stopall)

    def runner(self, *answers):
        return mock.patch.object(dc.subprocess, "run", side_effect=list(answers)).start()

    def test_tls_handshake_timeout_then_success_passes(self):
        r = self.runner(done(1, stderr=self.TLS), done(0))
        self.assertEqual(dc.main(["deps-check.py", "download", "sdk/go"]), 0)
        self.assertEqual(r.call_count, 2)
        self.assertEqual(r.call_args.args[0], ["go", "list", "-deps", "-test", "./..."])
        self.assertEqual(r.call_args.kwargs["cwd"], "sdk/go")

    def test_three_timeouts_fail(self):
        r = self.runner(*[done(1, stderr=self.TLS)] * 3)
        self.assertEqual(dc.main(["deps-check.py", "download", "sdk/go"]), 1)
        self.assertEqual(r.call_count, 3)

    def test_a_missing_module_fails_at_once(self):
        r = self.runner(done(1, stderr=self.GONE), done(0))
        self.assertEqual(dc.main(["deps-check.py", "download", "sdk/go"]), 1)
        self.assertEqual(r.call_count, 1)
        self.sleep.assert_not_called()

    def test_no_module_dir_is_a_usage_error(self):
        self.assertEqual(dc.main(["deps-check.py", "download"]), 2)


class RecentRelease(unittest.TestCase):
    # A Go module release younger than 7 days is reported, not failed (CA m823),
    # fed canned `go list -m -u -json` entries against a fixed now.
    NOW = datetime.datetime(2026, 10, 20, 12, 0, tzinfo=datetime.timezone.utc)
    GOMOD = ["require (\n",
             "\tgithub.com/minio/minlz v1.2.2\n",
             "\tgolang.org/x/telemetry v0.1.0 // held: waits on the image cache\n",
             ")\n"]

    def setUp(self):
        mock.patch.object(dc, "now", return_value=self.NOW).start()
        self.out = mock.patch("sys.stdout", new_callable=io.StringIO).start()
        self.addCleanup(mock.patch.stopall)

    def entry(self, path="github.com/minio/minlz", age=None, time=None):
        upd = {"Path": path, "Version": "v1.2.3"}
        if age is not None:
            upd["Time"] = (self.NOW - age).strftime("%Y-%m-%dT%H:%M:%SZ")
        if time is not None:
            upd["Time"] = time
        return {"Path": path, "Version": "v1.2.2", "Update": upd}

    def check(self, m):
        rep = dc.Report()
        dc.check_module(rep, m, self.GOMOD)
        return rep, self.out.getvalue()

    def test_two_days_old_is_reported_not_counted(self):
        rep, out = self.check(self.entry(age=datetime.timedelta(days=2)))
        self.assertEqual(rep.behind, 0)
        self.assertEqual(out, "  recent  github.com/minio/minlz v1.2.2 (latest v1.2.3, released 2026-10-18, "
                              "2 d ago): reported, fails after 7 days\n")

    def test_eight_days_old_is_behind(self):
        rep, out = self.check(self.entry(age=datetime.timedelta(days=8)))
        self.assertEqual(rep.behind, 1)
        self.assertTrue(out.startswith("  BEHIND  github.com/minio/minlz v1.2.2 (latest v1.2.3)"))

    def test_exactly_seven_days_old_is_behind(self):
        rep, out = self.check(self.entry(age=dc.RECENT))
        self.assertEqual(rep.behind, 1)
        self.assertTrue(out.startswith("  BEHIND  "))

    def test_no_time_is_behind(self):
        rep, out = self.check(self.entry())
        self.assertEqual(rep.behind, 1)
        self.assertTrue(out.startswith("  BEHIND  "))

    def test_a_time_that_does_not_parse_is_behind(self):
        rep, _ = self.check(self.entry(time="yesterday"))
        self.assertEqual(rep.behind, 1)

    def test_go_nanoseconds_parse(self):
        rep, out = self.check(self.entry(time="2026-10-19T11:34:56.123456789Z"))
        self.assertEqual(rep.behind, 0)
        self.assertIn("released 2026-10-19, 1 d ago", out)

    def test_held_two_days_old_prints_held(self):
        rep, out = self.check(self.entry("golang.org/x/telemetry", age=datetime.timedelta(days=2)))
        self.assertEqual(rep.behind, 0)
        self.assertEqual(out, "  held    golang.org/x/telemetry v1.2.2 (latest v1.2.3): waits on the image cache\n")

    def test_go_modules_exit_code_ignores_a_recent_release(self):
        listed = json.dumps(self.entry(age=datetime.timedelta(days=2)))
        edit = json.dumps({"Require": [{"Path": "github.com/minio/minlz"}]})
        mock.patch.object(dc.subprocess, "run", side_effect=[done(0, edit), done(0, listed)]).start()
        mock.patch.object(dc.shutil, "which", return_value="/usr/bin/git").start()
        mock.patch("builtins.open", mock.mock_open(read_data="".join(self.GOMOD))).start()
        with mock.patch.dict(os.environ, {"DEPS_SEED_GOMODCACHE": ""}):
            self.assertEqual(dc.main(["deps-check.py", "go", "sdk/go"]), 0)


class ToolchainRun(unittest.TestCase):
    """One toolchain() run over the repository's pins, with every upstream answer given here."""

    def setUp(self):
        mock.patch.object(dc.time, "sleep").start()
        self.out = mock.patch("sys.stdout", new_callable=io.StringIO).start()
        self.addCleanup(mock.patch.stopall)
        pins = dc.load_pins(os.path.join(HERE, "tool-pins.sh"))
        self.codename = pins["BASE_IMAGE"].split(":", 1)[1].split("-", 1)[0]
        mock.patch.object(dc, "DOCKERFILE_PINS", []).start()
        mock.patch.object(dc, "load_pins", return_value=pins).start()
        mock.patch.object(dc, "latest_tag", return_value=(0,)).start()
        mock.patch.object(dc, "dpkg_version", return_value=(999,)).start()
        # The digest each image's tag names now; an exception is a failed lookup.
        self.digests = {pins["BASE_IMAGE"]: pins["BASE_DIGEST"],
                        pins["ESP_BASE_IMAGE"]: pins["ESP_BASE_DIGEST"]}
        mock.patch.object(dc, "base_digest", side_effect=self.digest).start()

    def digest(self, image):
        answer = self.digests[image]
        if isinstance(answer, Exception):
            raise answer
        return answer

    def toolchain(self, go_body):
        def fetch(url, *args, **kwargs):
            if url.startswith("https://go.dev/"):
                return go_body, {}
            return f"Codename: {self.codename}\n", {}
        with mock.patch.object(dc, "fetch", side_effect=fetch):
            return dc.toolchain(), self.out.getvalue()


class GoAnswer(ToolchainRun):
    """go.dev's VERSION answer must name a release; an answer with no version is a failed lookup, never "ok go"."""

    def test_no_version_in_the_answer_fails(self):
        rep, out = self.toolchain("<!DOCTYPE html>\n<html>\n")
        self.assertEqual(rep.failed, 1)
        self.assertEqual(rep.behind, 0)
        self.assertIn("FAILED  go:", out)
        self.assertNotIn("  ok      go ", out)

    def test_a_debian_answer_with_no_codename_fails_and_the_run_goes_on(self):
        with mock.patch.object(dc, "fetch", side_effect=lambda url, *a, **k: (
                "go1.27.5\n" if url.startswith("https://go.dev/") else "<html>\n", {})):
            rep, out = dc.toolchain(), self.out.getvalue()
        self.assertEqual((rep.failed, rep.behind), (1, 0))
        self.assertIn("FAILED  base image: https://deb.debian.org/", out)
        self.assertIn("  ok      trivy ", out)

    def test_an_empty_answer_fails_and_the_run_goes_on(self):
        rep, out = self.toolchain("")
        self.assertEqual(rep.failed, 1)
        self.assertIn("  ok      trivy ", out)

    def test_a_release_line_passes(self):
        rep, out = self.toolchain("go1.27.5\ntime 2026-01-01T00:00:00Z\n")
        self.assertEqual(rep.failed, 0)
        self.assertIn("  ok      go 1.27.5", out)

    def test_report_check_refuses_an_empty_latest(self):
        rep = dc.Report()
        rep.check("go", (1, 27, 4), (), "")
        self.assertEqual(rep.failed, 1)
        self.assertEqual(rep.behind, 0)
        self.assertEqual(self.out.getvalue(), "  FAILED  go: no version number in upstream's answer\n")

    def test_report_check_refuses_an_empty_pin(self):
        rep = dc.Report()
        rep.check("go", (), (1, 27, 4), "")
        self.assertEqual(rep.failed, 1)
        self.assertEqual(rep.behind, 0)
        self.assertEqual(self.out.getvalue(), "  FAILED  go: no version number in the pin\n")

    def test_report_check_refuses_both_empty(self):
        # The pin is checked first, so it is the side named.
        rep = dc.Report()
        rep.check("go", (), (), "")
        self.assertEqual(rep.failed, 1)
        self.assertEqual(rep.behind, 0)
        self.assertEqual(self.out.getvalue(), "  FAILED  go: no version number in the pin\n")
        self.assertNotIn("  ok      go", self.out.getvalue())

    def test_a_pin_with_no_number_fails_and_the_run_goes_on(self):
        pins = dict(dc.load_pins.return_value, GO_VERSION="latest")
        self.assertEqual(dc.numbers(pins["GO_VERSION"]), ())
        with mock.patch.object(dc, "load_pins", return_value=pins):
            rep, out = self.toolchain("go1.27.4\n")
        self.assertEqual(rep.failed, 1)
        self.assertIn("FAILED  go: no version number in the pin", out)
        self.assertNotIn("  ok      go ", out)
        self.assertIn("  ok      trivy ", out)


class EspBase(ToolchainRun):
    """The esp32 image's Ubuntu base: its tag must still name the pinned digest."""

    NEWER = "sha256:" + "0" * 64

    def setUp(self):
        super().setUp()
        self.pins = dc.load_pins.return_value
        self.pins.pop("HELD_ESP_BASE_DIGEST", None)
        self.image = self.pins["ESP_BASE_IMAGE"]
        self.pinned = f"{self.image}@{self.pins['ESP_BASE_DIGEST']}"
        self.debian_ok = f"  ok      {self.pins['BASE_IMAGE']}@{self.pins['BASE_DIGEST']}\n"

    def run_(self):
        rep, out = self.toolchain("go1.27.5\n")
        return (rep.failed, rep.behind), out

    def test_a_current_digest_is_ok(self):
        counts, out = self.run_()
        self.assertEqual(counts, (0, 0))
        self.assertIn(f"  ok      {self.pinned}\n", out)

    def test_a_stale_digest_is_behind_and_counted(self):
        self.digests[self.image] = self.NEWER
        counts, out = self.run_()
        self.assertEqual(counts, (0, 1))
        self.assertIn(f"  BEHIND  {self.pinned}: the tag now names {self.NEWER}\n", out)
        self.assertIn(self.debian_ok, out)

    def test_a_held_digest_is_not_counted(self):
        self.digests[self.image] = self.NEWER
        self.pins["HELD_ESP_BASE_DIGEST"] = "waits on the IDF image"
        counts, out = self.run_()
        self.assertEqual(counts, (0, 0))
        self.assertIn(f"  held    {self.pinned} (tag now {self.NEWER}): waits on the IDF image\n", out)

    def test_a_reason_for_the_other_base_does_not_hold_it(self):
        self.digests[self.image] = self.NEWER
        self.pins["HELD_BASE_DIGEST"] = "another image's reason"
        self.assertEqual(self.run_()[0], (0, 1))

    def test_a_failed_lookup_fails_and_the_run_goes_on(self):
        self.digests[self.image] = dc.LookupFailed("no answer")
        counts, out = self.run_()
        self.assertEqual(counts, (1, 0))
        self.assertIn("  FAILED  esp base image: no answer\n", out)
        self.assertIn(self.debian_ok, out)
        self.assertIn("  ok      trivy ", out)

    def test_a_failed_lookup_of_the_other_base_does_not_hide_it(self):
        self.digests[self.pins["BASE_IMAGE"]] = dc.LookupFailed("no answer")
        self.digests[self.image] = self.NEWER
        counts, out = self.run_()
        self.assertEqual(counts, (1, 1))
        self.assertIn("  FAILED  base image: no answer\n", out)
        self.assertIn(f"  BEHIND  {self.pinned}:", out)

    def test_a_dockerfile_default_that_differs_is_refused(self):
        (_, keys), = DOCKERFILE_PINS
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "Dockerfile")
            mock.patch.object(dc, "DOCKERFILE_PINS", [(path, keys)]).start()
            for differs in (None, "ESP_BASE_IMAGE", "ESP_BASE_DIGEST"):
                with self.subTest(differs=differs):
                    with open(path, "w", encoding="utf-8") as f:
                        f.writelines(f"ARG {key}={'other' if key == differs else self.pins[key]}\n" for key in keys)
                    counts, out = self.run_()
                    self.assertEqual(counts, (1 if differs else 0, 0))
                    if differs:
                        self.assertIn(f"  FAILED  dockerfile pins: {path}: ARG {differs}=other but ", out)

    def test_the_dockerfile_defaults_are_the_pins(self):
        repo = os.path.dirname(HERE)
        mock.patch.object(dc, "DOCKERFILE_PINS",
                          [(os.path.join(repo, path), keys) for path, keys in DOCKERFILE_PINS]).start()
        counts, out = self.run_()
        self.assertEqual(counts, (0, 0), out)


if __name__ == "__main__":
    unittest.main()
