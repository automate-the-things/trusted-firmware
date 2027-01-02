"""lwip_upstream_check.py against a local fake upstream: a match passes, one
changed byte, a file upstream lacks, a commit upstream lacks, an HTTP error
status or a TLS error fails, and an unreachable upstream skips with its reason
instead of passing."""
import hashlib
import http.server
import io
import os
import shutil
import socket
import socketserver
import ssl
import struct
import subprocess
import sys
import tarfile
import tempfile
import threading
import unittest
import urllib.error
import zipfile
from contextlib import redirect_stdout
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lwip_upstream_check as luc  # noqa: E402

GIT = ["git", "-c", "user.name=t", "-c", "user.email=t@example.invalid",
       "-c", "commit.gpgsign=false", "-c", "init.defaultBranch=master"]

# How long, in seconds, a loopback server waits on a silent client, and how
# long a test waits for its server's thread to end. No passing test waits
# either out, so both are long enough for a loaded machine.
CLIENT_BOUND = 30
STOP_BOUND = 60


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


class StatusHandler(http.server.BaseHTTPRequestHandler):
    """Answers a GET of /<status>/<name> with that status."""

    def do_GET(self):
        self.send_response(int(self.path.split("/")[1]))
        self.end_headers()

    def log_message(self, *args):
        pass


class PlainHandler(socketserver.StreamRequestHandler):
    """Answers a TLS ClientHello with bytes that are not TLS."""

    def handle(self):
        # The whole record is read first: closing with a part of it unread
        # could reset the connection before the client has read the answer.
        header = self.rfile.read(5)
        self.rfile.read(int.from_bytes(header[3:5], "big"))
        self.wfile.write(b"this is not TLS\r\n")


class ResetHandler(socketserver.BaseRequestHandler):
    """Resets the connection once the TLS ClientHello has begun to arrive."""

    def handle(self):
        self.request.recv(1)
        # A linger of 0 s makes close send a reset, not an orderly end.
        self.request.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        self.request.close()


class LoopbackServer(http.server.HTTPServer):
    """A server on a free loopback port, over TLS if tls is a context. No wait
    on an accepted socket, the TLS handshake included, lasts past bound."""

    def __init__(self, handler, tls, bound):
        super().__init__(("127.0.0.1", 0), handler)
        self.tls, self.bound = tls, bound

    def get_request(self):
        sock, addr = super().get_request()
        sock.settimeout(self.bound)
        if self.tls:
            sock = self.tls.wrap_socket(sock, server_side=True)
        return sock, addr


class LwipUpstreamCheckTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.up = os.path.join(self.tmp, "upstream")
        files = {"COPYING": b"licence\n", "README": b"readme\n",
                 "src/core/a.c": b"int a;\n", "src/include/lwip/a.h": b"#define A 1\n",
                 "src/apps/unvendored.c": b"not copied\n", "doc/x.txt": b"doc\n"}
        for p, d in files.items():
            write(os.path.join(self.up, p), d)
        run = lambda *a: subprocess.run(GIT + ["-C", self.up, *a], check=True,
                                        capture_output=True)
        run("init", "-q")
        run("config", "uploadpack.allowAnySHA1InWant", "true")
        run("add", "-A")
        run("commit", "-q", "-m", "upstream")
        self.commit = subprocess.run(["git", "-C", self.up, "rev-parse", "HEAD"],
                                     check=True, capture_output=True).stdout.decode().strip()
        self.url = "file://" + self.up
        self.vend = os.path.join(self.tmp, "vendored")
        for p in ("COPYING", "README", "src/core/a.c", "src/include/lwip/a.h"):
            write(os.path.join(self.vend, p), files[p])
        write(os.path.join(self.vend, "SHA256SUMS"), b"not compared\n")

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def check(self, url=None, commit=None):
        out = io.StringIO()
        with redirect_stdout(out):
            rc = luc.main(["x", self.vend, url or self.url, commit or self.commit])
        return rc, out.getvalue()

    def test_a_byte_identical_subset_passes(self):
        rc, out = self.check()
        self.assertEqual(rc, 0, out)
        self.assertIn("PASS: 4 vendored files", out)

    def test_one_changed_byte_fails(self):
        write(os.path.join(self.vend, "src/core/a.c"), b"int b;\n")
        rc, out = self.check()
        self.assertEqual(rc, 1, out)
        self.assertIn("src/core/a.c: differs from upstream at byte 4", out)
        self.assertIn("FAIL", out)

    def test_a_file_upstream_lacks_fails(self):
        write(os.path.join(self.vend, "src/core/extra.c"), b"x\n")
        rc, out = self.check()
        self.assertEqual(rc, 1, out)
        self.assertIn("src/core/extra.c: not in upstream", out)

    def test_a_missing_licence_fails(self):
        os.remove(os.path.join(self.vend, "COPYING"))
        rc, out = self.check()
        self.assertEqual(rc, 1, out)
        self.assertIn("COPYING: missing from the vendored tree", out)

    def test_a_commit_upstream_lacks_fails(self):
        rc, out = self.check(commit="0" * 40)
        self.assertEqual(rc, 1, out)
        self.assertIn("FAIL", out)

    def test_an_unreachable_upstream_skips_with_its_reason(self):
        rc, out = self.check(url="file://" + os.path.join(self.tmp, "nowhere"))
        self.assertEqual(rc, 0, out)
        self.assertIn("SKIP (no network:", out)
        self.assertNotIn("PASS", out)

    def archive(self, kind, crlf=False):
        """Packs the upstream tree under one top directory, as a release
        archive does; returns its file:// URL and SHA-256."""
        out = os.path.join(self.tmp, "release." + kind)
        top = "lwip-STABLE-9_9_9_RELEASE/"
        names = []
        for d, _, fs in os.walk(self.up):
            if ".git" in d.split(os.sep):
                continue
            names += [os.path.join(d, f) for f in fs]
        if kind == "zip":
            with zipfile.ZipFile(out, "w") as z:
                for n in names:
                    with open(n, "rb") as f:
                        data = f.read()
                    z.writestr(top + os.path.relpath(n, self.up),
                               data.replace(b"\n", b"\r\n") if crlf else data)
        else:
            with tarfile.open(out, "w:gz") as t:
                for n in names:
                    t.add(n, top + os.path.relpath(n, self.up))
        with open(out, "rb") as f:
            return "file://" + out, hashlib.sha256(f.read()).hexdigest()

    def check_archive(self, url, sha):
        out = io.StringIO()
        with redirect_stdout(out):
            rc = luc.main(["x", "--archive", self.vend, url, sha])
        return rc, out.getvalue()

    def test_a_byte_identical_release_tarball_passes_with_its_sha256(self):
        url, sha = self.archive("tar.gz")
        rc, out = self.check_archive(url, sha.upper())
        self.assertEqual(rc, 0, out)
        self.assertIn("PASS: 4 vendored files", out)
        self.assertIn(sha + ", matched", out)

    def test_a_byte_identical_release_zip_passes(self):
        url, sha = self.archive("zip")
        rc, out = self.check_archive(url, sha)
        self.assertEqual(rc, 0, out)
        self.assertIn("PASS: 4 vendored files", out)

    def test_an_archive_with_another_sha256_fails_and_compares_nothing(self):
        url, sha = self.archive("tar.gz")
        rc, out = self.check_archive(url, "0" * 64)
        self.assertEqual(rc, 1, out)
        self.assertIn("FAIL: %s has SHA-256 %s" % (url, sha), out)
        self.assertNotIn("PASS", out)

    def test_one_changed_byte_against_the_archive_fails_naming_the_file(self):
        url, sha = self.archive("tar.gz")
        write(os.path.join(self.vend, "src/core/a.c"), b"int b;\n")
        rc, out = self.check_archive(url, sha)
        self.assertEqual(rc, 1, out)
        self.assertIn("src/core/a.c: differs from the archive at byte 4\n", out)
        self.assertIn("FAIL: 1 of 4", out)

    def test_an_archive_with_crlf_line_endings_is_not_byte_identical(self):
        url, sha = self.archive("zip", crlf=True)
        rc, out = self.check_archive(url, sha)
        self.assertEqual(rc, 1, out)
        self.assertIn("(line endings only)", out)
        self.assertIn("FAIL: 4 of 4", out)

    def test_an_unreachable_archive_skips_with_its_reason(self):
        rc, out = self.check_archive("file://" + os.path.join(self.tmp, "nowhere.tar.gz"), "0" * 64)
        self.assertEqual(rc, 0, out)
        self.assertIn("SKIP (no network:", out)
        self.assertNotIn("PASS", out)

    def serve(self, cert=None, handler=StatusHandler, bound=CLIENT_BOUND):
        """Starts a loopback server, over TLS with cert (a PEM file holding
        the key too), and returns its host:port."""
        tls = None
        if cert:
            tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            tls.load_cert_chain(cert)
        server = LoopbackServer(handler, tls, bound)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(self.stop, server, thread)
        self.bypass_proxy()
        return "127.0.0.1:%d" % server.server_port

    def stop(self, server, thread):
        """Ends server; fails if its thread outlives STOP_BOUND."""
        # shutdown waits for the serving loop without a bound of its own, so
        # it runs aside and the bounded join does the waiting.
        threading.Thread(target=server.shutdown, daemon=True).start()
        thread.join(STOP_BOUND)
        server.server_close()
        if thread.is_alive():
            self.fail("the loopback server's thread still runs %d s after shutdown" % STOP_BOUND)

    def bypass_proxy(self):
        env = mock.patch.dict(os.environ, {"no_proxy": "127.0.0.1"})
        env.start()
        self.addCleanup(env.stop)

    def self_signed(self):
        """Returns a PEM file with a new key and its own certificate."""
        cert = os.path.join(self.tmp, "self-signed.pem")
        subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt",
                        "ec_paramgen_curve:prime256v1", "-nodes", "-days", "1",
                        "-subj", "/CN=127.0.0.1", "-keyout", cert, "-out", cert + ".crt"],
                       check=True, capture_output=True)
        with open(cert, "ab") as pem, open(cert + ".crt", "rb") as crt:
            pem.write(crt.read())
        return cert

    def test_an_http_error_status_fails(self):
        host = self.serve()
        for status in (403, 404, 503):
            with self.subTest(status=status):
                url = "http://%s/%d/release.zip" % (host, status)
                rc, out = self.check_archive(url, "0" * 64)
                self.assertEqual(rc, 1, out)
                self.assertIn("FAIL: %s: HTTP Error %d" % (url, status), out)
                self.assertNotIn("SKIP", out)

    def test_a_refused_certificate_fails(self):
        url = "https://%s/200/release.zip" % self.serve(self.self_signed())
        rc, out = self.check_archive(url, "0" * 64)
        self.assertEqual(rc, 1, out)
        self.assertIn("FAIL: %s: " % url, out)
        self.assertIn("CERTIFICATE_VERIFY_FAILED", out)
        self.assertNotIn("SKIP", out)

    def test_an_answer_that_is_not_tls_fails(self):
        url = "https://%s/release.zip" % self.serve(handler=PlainHandler)
        rc, out = self.check_archive(url, "0" * 64)
        self.assertEqual(rc, 1, out)
        self.assertIn("FAIL: %s: " % url, out)
        self.assertIn("SSL", out)
        self.assertNotIn("SKIP", out)

    def test_a_connection_reset_during_the_handshake_skips_with_its_reason(self):
        url = "https://%s/release.zip" % self.serve(handler=ResetHandler)
        rc, out = self.check_archive(url, "0" * 64)
        self.assertEqual(rc, 0, out)
        self.assertIn("SKIP (no network: %s: " % url, out)
        self.assertIn("reset", out)

    def test_a_refused_connection_skips_with_its_reason(self):
        self.bypass_proxy()
        # Bound but not listening: the port refuses, and nothing else takes it.
        with socket.socket() as held:
            held.bind(("127.0.0.1", 0))
            url = "https://127.0.0.1:%d/release.zip" % held.getsockname()[1]
            rc, out = self.check_archive(url, "0" * 64)
        self.assertEqual(rc, 0, out)
        self.assertIn("SKIP (no network: %s: " % url, out)
        self.assertIn("refused", out)

    def test_a_tls_error_fails_and_a_timeout_or_unresolved_name_skips(self):
        late = "The handshake operation timed out"
        for error, want in (
                (ssl.SSLError(1, "bad record mac"), 1),
                (urllib.error.URLError(ssl.SSLError(1, "bad record mac")), 1),
                (urllib.error.URLError(ssl.SSLEOFError(8, "EOF occurred in violation of protocol")), 1),
                (urllib.error.URLError(ConnectionResetError(104, "Connection reset by peer")), 0),
                (ssl.SSLError(late), 0),
                (urllib.error.URLError(ssl.SSLError(late)), 0),
                (TimeoutError(late), 0),
                (urllib.error.URLError(TimeoutError(late)), 0),
                (urllib.error.URLError(socket.gaierror(-2, "Name or service not known")), 0)):
            with self.subTest(error=repr(error)), \
                    mock.patch.object(luc, "fetch_archive", side_effect=error):
                rc, out = self.check_archive("https://example.invalid/release.zip", "0" * 64)
                self.assertEqual(rc, want, out)
                self.assertIn(" FAIL: " if want else " SKIP (no network: ", out)

    def test_a_silent_client_does_not_hold_a_loopback_server(self):
        for name, cert in (("plain", None), ("tls", self.self_signed())):
            with self.subTest(name):
                host, port = self.serve(cert, bound=0.1).split(":")
                with socket.create_connection((host, int(port)), timeout=CLIENT_BOUND) as c:
                    self.assertEqual(c.recv(1), b"", "the server kept the connection")


if __name__ == "__main__":
    unittest.main()
