"""Tests for `make boot-flash-uds` and `make boot-provision-uds`: the soft tier's
UDS, placed at flash time (#7, #1714).

boot-flash-uds is DEVELOPMENT ONLY and in mk/boot-bench.mk; boot-provision-uds,
in mk/boot.mk, does the same to the release tfw-boot. They run here end to end
through make, with a stand-in `avrdude` first on PATH that touches no
programmer: it answers the EESAVE read from a JSON file, copies the image it is
told to write, and fails the write when asked. TMPDIR is a directory of the
test's own, so whatever the recipe leaves there is seen. The keys are
throwaways in that directory, the images are built once for the class, and the
test removes all of it. Without avr-gcc it fails; it never skips.
"""

import hashlib
import json
import os
import pathlib
import re
import shlex
import shutil
import stat
import subprocess
import tempfile
import unittest

import test_cortex_m_flash
import test_lock_check
from test_bench_key import (BOARD, ROOT, ROW, SPKI_P256, ihex, make, make_var, public_der,
                            require_avr_gcc, sha256, symbol, throwaway_key)

# The stand-in. $FAKE_AVRDUDE_STATE holds the fuses and the lock byte, "error"
# for one that cannot be read; a flash write copies its file to
# $FAKE_AVRDUDE_FLASHED/<n>.hex, unless $FAKE_AVRDUDE_FAIL is set, and logs the
# programmer and whether the file was there to $FAKE_AVRDUDE_LOG. Then
# $FAKE_AVRDUDE_AFTER, JSON, changes the state, and $FAKE_AVRDUDE_MISMATCH, an
# address, fails the verification there in the words of avrdude 6 and of 8.
# Every call is a line of $FAKE_AVRDUDE_LOG.calls.
FAKE_AVRDUDE = r'''#!/usr/bin/env python3
import json, os, shutil, sys
args = sys.argv[1:]
with open(os.environ["FAKE_AVRDUDE_LOG"] + ".calls", "a") as f:
    f.write(json.dumps(args) + "\n")
with open(os.environ["FAKE_AVRDUDE_STATE"]) as f:
    state = json.load(f)
def keep(new):
    state.update(new)
    with open(os.environ["FAKE_AVRDUDE_STATE"], "w") as f:
        json.dump(state, f)
ops = [args[i + 1] if a == "-U" else a[2:] for i, a in enumerate(args)
       if a == "-U" or a.startswith("-U")]
for op in ops:
    mem, rw, path, fmt = op.split(":", 3)
    if rw == "r" and path == "-":
        if state[mem] == "error":
            sys.exit(f"stand-in avrdude: cannot read {mem}")
        print(state[mem])
    elif rw == "w" and mem == "flash":
        with open(os.environ["FAKE_AVRDUDE_LOG"], "a") as f:
            f.write(json.dumps({"path": path, "there": os.path.isfile(path),
                                "real": os.path.realpath(path),
                                "isp": [a for a in args if a[:2] in ("-c", "-P")]}) + "\n")
        if os.environ.get("FAKE_AVRDUDE_FAIL"):
            print("avrdude: stand-in: flash write failed", file=sys.stderr)
            sys.exit(1)
        out = os.environ["FAKE_AVRDUDE_FLASHED"]
        shutil.copy(path, os.path.join(out, f"{len(os.listdir(out))}.hex"))
        keep(json.loads(os.environ.get("FAKE_AVRDUDE_AFTER", "{}")))
        if os.environ.get("FAKE_AVRDUDE_MISMATCH"):
            sys.path.insert(0, os.environ["FAKE_AVRDUDE_SCRIPTS"])
            from test_bench_key import ihex
            at = int(os.environ["FAKE_AVRDUDE_MISMATCH"])
            byte = ihex(__import__("pathlib").Path(path))[at]
            print(f"avrdude: verification error, first mismatch at byte 0x{at:04x}\n"
                  f"         0xff != 0x{byte:02x}\n"
                  f"avrdude error: verification mismatch\n"
                  f"        device 0xff != input 0x{byte:02x} at addr 0x{at:04x} (error)",
                  file=sys.stderr)
            sys.exit(1)
    elif rw == "r" and mem in ("eeprom", "flash"):
        with open(path, "w") as f:
            f.write(f"the {mem} of the part\n")
    elif rw == "w" and mem == "eeprom":
        pass
    elif rw == "w" and mem == "hfuse":
        keep({mem: path})
    else:
        sys.exit(f"stand-in avrdude: no {op}")
'''

# The ATmega2560's high fuse with EESAVE (bit 3) programmed, and without.
HFUSE_EESAVE = "0xd0"
HFUSE_NO_EESAVE = "0xd8"
# Its lock byte as its maker ships it: BLB12 and BLB11 programmed, LB2 and LB1 not.
LOCK_FACTORY = "0xcf"


def public_pem(key):
    """The PEM PUBLIC KEY of `key`, in a file beside it."""
    out = key.with_suffix(".pub")
    subprocess.run(["openssl", "pkey", "-in", str(key), "-pubout", "-out", str(out)],
                   check=True, capture_output=True)
    return out


class BootFlashUds(unittest.TestCase):

    @classmethod
    def setUpClass(cls):
        require_avr_gcc()
        cls.tmp = tempfile.TemporaryDirectory(prefix="tfw-uds-test-")
        cls.dir = pathlib.Path(cls.tmp.name)
        cls.key = throwaway_key(cls.dir / "keys" / "k.pem")
        cls.image_key = throwaway_key(cls.dir / "keys" / "image.pem")
        cls.vars = [f"BOARD={BOARD}", f"BUILD_DIR={cls.dir / 'build'}", *ROW,
                    f"BENCH_KEY={cls.key}", f"BENCH_PUBKEY={public_pem(cls.key)}"]
        r = make([*cls.vars, "bootloader", "boot-bench"], dict(os.environ, HOME=str(cls.dir)))
        if r.returncode != 0:
            cls.tmp.cleanup()
            raise AssertionError(r.stdout[-2000:] + r.stderr[-2000:])
        cls.target = pathlib.Path(make_var("$(BOOT_TARGET)", cls.vars))
        cls.bench = cls.target.parent / "tfw-boot-bench.hex"
        cls.record = pathlib.Path(make_var("$(BOOT_UDS_RECORD)", cls.vars))
        cls.slot = symbol(make_var("$(ARCH_NM)", cls.vars),
                          cls.target.with_suffix(".elf"), "uds_slot")
        cls.key_slot = symbol(make_var("$(ARCH_NM)", cls.vars),
                              cls.target.with_suffix(".elf"), "tfw_boot_p256_key")

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def setUp(self):
        self.run_dir = pathlib.Path(tempfile.mkdtemp(dir=self.dir, prefix="run-"))
        bindir = self.run_dir / "bin"
        bindir.mkdir()
        self.stand_in("avrdude", FAKE_AVRDUDE)
        self.tmpdir = self.run_dir / "tmp"
        self.tmpdir.mkdir()
        self.flashed = self.run_dir / "flashed"
        self.flashed.mkdir()
        self.state = self.run_dir / "part.json"
        self.part()
        self.log = self.run_dir / "avrdude.log"
        self.log.write_text("")
        self.env = dict(os.environ, HOME=str(self.run_dir), TMPDIR=str(self.tmpdir),
                        PATH=f"{bindir}{os.pathsep}{os.environ['PATH']}",
                        FAKE_AVRDUDE_STATE=str(self.state), FAKE_AVRDUDE_LOG=str(self.log),
                        FAKE_AVRDUDE_FLASHED=str(self.flashed),
                        FAKE_AVRDUDE_SCRIPTS=str(ROOT / "scripts"))
        self.record.unlink(missing_ok=True)

    def stand_in(self, name, text):
        """`text` as the program `name`, first on PATH."""
        fake = self.run_dir / "bin" / name
        fake.write_text(text)
        fake.chmod(fake.stat().st_mode | stat.S_IXUSR)

    def part(self, hfuse=HFUSE_EESAVE, lock=LOCK_FACTORY):
        self.state.write_text(json.dumps({"lfuse": "0xff", "hfuse": hfuse, "efuse": "0xfd",
                                          "lock": lock}))

    def flash(self, *extra, env=None):
        return make([*self.vars, *extra, "boot-flash-uds"], env or self.env)

    def provision(self, *extra, pubkey=None, env=None):
        return make([*self.vars, f"BOOT_PUBKEY={pubkey or public_pem(self.image_key)}", *extra,
                     "boot-provision-uds"], env or self.env)

    def assert_refused(self, r, why):
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn(why, r.stderr)
        self.assertEqual(self.writes(), [])
        self.assertEqual(list(self.tmpdir.iterdir()), [])

    def assert_part_untouched(self):
        """No avrdude ran: nothing was read from a part, or sent to one."""
        self.assertFalse(self.log.with_name(self.log.name + ".calls").exists())

    def writes(self):
        return [json.loads(l) for l in self.log.read_text().splitlines()]

    def flashed_images(self):
        return sorted(self.flashed.iterdir(), key=lambda p: int(p.stem))

    def uds_of(self, image):
        at, size = self.slot
        mem = ihex(image)
        return bytes(mem[a] for a in range(at, at + size))

    def test_the_flashed_image_differs_from_the_bench_image_only_in_the_uds(self):
        r = self.flash()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        (image,) = self.flashed_images()
        at, size = self.slot
        self.assertEqual(size, 32)
        bench, flashed = ihex(self.bench), ihex(image)
        self.assertEqual(bench.keys(), flashed.keys())
        differ = {a for a in bench if bench[a] != flashed[a]}
        self.assertTrue(differ)
        self.assertLessEqual(differ, set(range(at, at + 32)))
        self.assertEqual(self.uds_of(self.bench), b"\xff" * 32)

    def test_two_runs_flash_two_uds(self):
        for _ in range(2):
            r = self.flash()
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        first, second = (self.uds_of(p) for p in self.flashed_images())
        self.assertNotEqual(first, second)
        self.assertNotIn(b"\xff" * 32, (first, second))

    def test_the_temporary_image_is_gone_after_a_flash(self):
        r = self.flash()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        (write,) = self.writes()
        self.assertTrue(write["there"])
        self.assertTrue(write["path"].startswith(f"{self.tmpdir}/tfw-uds."), write)
        self.assertEqual(list(self.tmpdir.iterdir()), [])

    def test_the_temporary_image_is_in_memory_where_the_host_allows_it(self):
        env = {k: v for k, v in self.env.items() if k != "TMPDIR"}
        shm = "/dev/shm" if os.access("/dev/shm", os.W_OK) else "/tmp"
        # /dev/shm on tmpfs, on a disk, and a stat that cannot say.
        for answer, where in (("echo tmpfs", shm), ("echo ext2/ext3", "/tmp"), ("exit 1", "/tmp")):
            for run in (self.flash, self.provision):
                with self.subTest(answer=answer, target=run.__name__):
                    self.stand_in("stat", "#!/bin/sh\n"
                                  f"if [ \"$1\" = -f ]; then {answer}; exit; fi\n"
                                  f"exec '{shutil.which('stat')}' \"$@\"\n")
                    self.log.write_text("")
                    r = run(env=env)
                    self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                    (write,) = self.writes()
                    self.assertTrue(write["there"])
                    image = pathlib.Path(write["path"])
                    self.assertTrue(str(image).startswith(f"{where}/tfw-uds."), image)
                    self.assertFalse(image.parent.exists())

    def test_the_temporary_image_is_gone_after_a_failed_flash(self):
        r = self.flash(env=dict(self.env, FAKE_AVRDUDE_FAIL="1"))
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("FAILED", r.stderr)
        (write,) = self.writes()
        self.assertTrue(write["there"])
        self.assertEqual(list(self.tmpdir.iterdir()), [])
        self.assertFalse(self.record.exists())

    def test_a_refused_erase_flashes_nothing_and_leaves_nothing(self):
        # boot-flash's own EESAVE check refuses, inside boot-flash-uds.
        self.part(hfuse=HFUSE_NO_EESAVE)
        r = self.flash()
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("boot-flash-uds: REFUSED. EESAVE is not programmed", r.stderr)
        # Each command it offers is the goal that was run, with its row.
        row = " ".join(ROW)
        for way in ("BOOT_FIRST_FLASH=1", "BOOT_EEPROM_RESTORE=1"):
            self.assertRegex(r.stderr, rf"make boot-flash-uds BOARD={BOARD} {row}( \S+)* {way}")
        self.assertNotIn("make boot-flash ", r.stderr)
        self.assertEqual(self.writes(), [])
        self.assertEqual(list(self.tmpdir.iterdir()), [])
        self.assertFalse(self.record.exists())

    def test_only_the_image_hash_is_printed_and_kept(self):
        r = self.flash()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        (image,) = self.flashed_images()
        digest = sha256(image)
        self.assertIn(f"image SHA-256 {digest}", r.stdout)
        record = self.record.read_text()
        self.assertEqual(len(record.splitlines()), 1)
        self.assertIn(digest, record)
        self.assertIn("UDS not kept", record)
        uds = self.uds_of(image)
        for text in (r.stdout, r.stderr, record):
            self.assertNotIn(uds.hex(), text.lower())
            self.assertNotIn(hashlib.sha256(uds).hexdigest(), text)
        outputs = sorted(p.name for p in self.target.parent.iterdir() if p.is_file())
        self.assertEqual(outputs, ["link.err", "tfw-boot-bench.elf", "tfw-boot-bench.hex",
                                   "tfw-boot.elf", "tfw-boot.hex", "uds-flashed.sha256"])

    def test_the_unpatched_images_are_unchanged(self):
        paths = [self.target.with_suffix(".elf"), self.target.with_suffix(".hex"),
                 self.bench, self.bench.with_suffix(".elf")]
        before = [sha256(p) for p in paths]
        r = self.flash()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual([sha256(p) for p in paths], before)
        self.assertEqual(self.uds_of(self.target.with_suffix(".hex")), b"\xff" * 32)

    def test_a_dry_run_does_nothing(self):
        r = self.flash("-n")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(self.writes(), [])
        self.assertEqual(list(self.tmpdir.iterdir()), [])
        self.assertFalse(self.record.exists())

    def test_a_row_without_a_uds_slot_is_refused(self):
        r = make([f"BOARD={BOARD}", f"BUILD_DIR={self.run_dir / 'build'}",
                  "BOOT_TIER=atecc608a", "BOOT_MEASURE=atecc608a", "BOOT_SIG=atecc608a",
                  "BOOT_OTA=1", "BOOT_STORE=0", f"BENCH_KEY={self.key}", "boot-flash-uds"],
                 self.env)
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("boot-flash-uds: BOOT_TIER=atecc608a", r.stderr)
        self.assertEqual(self.writes(), [])

    def test_a_key_inside_the_tree_is_refused(self):
        inside = pathlib.Path(__file__).resolve().parent / "tfw-test-bench.pem"
        r = make([*self.vars, f"BENCH_KEY={inside}", "boot-flash-uds"], self.env)
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("inside the repository tree", r.stderr)
        self.assertEqual(self.writes(), [])
        self.assertFalse(inside.exists())

    def test_provision_uds_patches_the_release_boot_and_keeps_nothing(self):
        release = self.target.with_suffix(".hex")
        kept = {p: sha256(p) for p in self.target.parent.iterdir() if p.is_file()}
        # -x: every command the recipes run, its arguments expanded, on stderr.
        runs = [self.provision(".SHELLFLAGS=-xc") for _ in range(2)]
        for r in runs:
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn("+ mktemp -d", r.stderr)
        at, size = self.slot
        key_at, key_size = self.key_slot
        slots = {*range(at, at + size), *range(key_at, key_at + key_size)}
        before = ihex(release)
        images = self.flashed_images()
        for image in images:
            after = ihex(image)
            self.assertEqual(before.keys(), after.keys())
            self.assertLessEqual({a for a in before if before[a] != after[a]}, slots)
            self.assertEqual(SPKI_P256 + bytes(after[a] for a in range(key_at, key_at + key_size)),
                             public_der(self.image_key))
        drawn = [self.uds_of(p) for p in images]
        self.assertEqual(len({b"\xff" * 32, *drawn}), 3)
        for uds in drawn:
            for text in (t for r in runs for t in (r.stdout, r.stderr)):
                self.assertNotIn(uds.hex(), text.lower())
                self.assertNotIn(hashlib.sha256(uds).hexdigest(), text)
        for write in self.writes():
            self.assertTrue(write["path"].startswith(f"{self.tmpdir}/tfw-uds."), write)
        self.assertEqual(list(self.tmpdir.iterdir()), [])
        self.assertEqual({p: sha256(p) for p in self.target.parent.iterdir() if p.is_file()}, kept)

    def test_provision_uds_keeps_nothing_when_boot_flash_stops(self):
        r = self.provision(env=dict(self.env, FAKE_AVRDUDE_FAIL="1"))
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("FAILED", r.stderr)
        self.assertNotIn("lock-check", r.stdout)
        self.assertEqual(len(self.writes()), 1)
        self.assertEqual(list(self.tmpdir.iterdir()), [])
        self.log.write_text("")
        self.part(hfuse=HFUSE_NO_EESAVE)
        self.assert_refused(self.provision(), "REFUSED. EESAVE is not programmed")

    def test_provision_uds_refuses_a_bench_key(self):
        self.assert_refused(self.provision(pubkey=public_pem(self.key)),
                            "is the bench key's public half")

    def test_provision_uds_refuses_what_is_not_one_public_key(self):
        two = self.run_dir / "two.pem"
        two.write_text(public_pem(self.image_key).read_text() + self.image_key.read_text())
        for key in (self.key, self.image_key, two, self.run_dir / "none.pub"):
            with self.subTest(key=key.name):
                self.assert_refused(self.provision(pubkey=key), "is not one PEM PUBLIC KEY")
        p384 = public_pem(throwaway_key(self.run_dir / "p384.pem", "P-384"))
        self.assert_refused(self.provision(pubkey=p384), "is not a P-256 public key in PEM")
        r = make([*self.vars, "boot-provision-uds"], self.env)
        self.assert_refused(r, 'REFUSED. BOOT_PUBKEY=""')

    def test_provision_uds_refuses_when_the_keys_cannot_be_compared(self):
        self.stand_in("cmp", "#!/bin/sh\nexit 2\n")
        self.assert_refused(self.provision(), "could not compare")

    def test_provision_uds_refuses_a_key_that_does_not_convert(self):
        # A decoder that fails, one that writes nothing and one that stops short.
        for body in ("cat > /dev/null; exit 1", "cat > /dev/null", "head -c 63"):
            with self.subTest(body=body):
                self.stand_in("basenc", f"#!/bin/sh\n{body}\n")
                self.assert_refused(self.provision(), "could not write a public key's 64 bytes")
        # The first key converts and the bench key does not.
        self.stand_in("basenc", "#!/bin/sh\n"
                      f"if mkdir '{self.run_dir}/once' 2> /dev/null; then\n"
                      f"exec '{shutil.which('basenc')}' \"$@\"\n"
                      "else cat > /dev/null; fi\n")
        self.assert_refused(self.provision(), "bench.pub")

    def test_provision_uds_takes_the_key_file_name_as_data(self):
        pem = public_pem(self.image_key).read_text()
        for name in ("image'key.pub", "image$(id).pub", "a'\"`id`;$(id)$$,&b.pub"):
            key = self.run_dir / name
            for where in ("command line", "environment"):
                with self.subTest(name=name, where=where):
                    key.write_text(pem)
                    self.log.write_text("")
                    if where == "environment":
                        def run():
                            return make([*self.vars, "boot-provision-uds"],
                                        dict(self.env, BOOT_PUBKEY=str(key)))
                    else:
                        def run():
                            return self.provision(pubkey=key)
                    r = run()
                    self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                    self.assertEqual(len(self.writes()), 1)
                    self.log.write_text("")
                    key.unlink()
                    self.assert_refused(run(), f"BOOT_PUBKEY={key} is not one PEM PUBLIC KEY")

    def test_make_does_not_expand_the_key_file_name(self):
        ran = self.run_dir / "ran"
        name = f"$(shell touch {ran})"
        self.assert_refused(self.provision(pubkey=name), f'BOOT_PUBKEY="{name}" is not one path')
        self.assertFalse(ran.exists())
        r = make([*self.vars, "boot-provision-uds"], dict(self.env, BOOT_PUBKEY=name))
        self.assert_refused(r, f'BOOT_PUBKEY="{name}" is not one path')
        self.assertFalse(ran.exists())

    def test_make_does_not_expand_the_bench_key_names_or_tmpdir(self):
        ran = self.run_dir / "ran"
        name = f"$(shell touch {ran})"
        for var, why in (("BENCH_KEY", f'BENCH_KEY="{name}" is not one path'),
                         ("BENCH_PUBKEY", f'BENCH_PUBKEY names no file ("{name}")'),
                         ("TMPDIR", "mktemp: ")):
            given = [a for a in self.vars if not a.startswith(f"{var}=")]
            pub = f"BOOT_PUBKEY={public_pem(self.image_key)}"
            for where in ("command line", "environment"):
                with self.subTest(var=var, where=where):
                    ran.unlink(missing_ok=True)
                    if where == "environment":
                        r = make([*given, pub, "boot-provision-uds"], dict(self.env, **{var: name}))
                    else:
                        r = make([*given, pub, f"{var}={name}", "boot-provision-uds"], self.env)
                    self.assert_refused(r, why)
                    self.assertFalse(ran.exists())

    def test_provision_uds_takes_a_key_with_crlf_line_ends(self):
        crlf = self.run_dir / "crlf.pub"
        pem = public_pem(self.image_key).read_bytes().replace(b"\n", b"\r\n")
        crlf.write_bytes(pem)
        r = self.provision(pubkey=crlf)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(len(self.writes()), 1)
        self.log.write_text("")
        for more in (pem, self.image_key.read_bytes().replace(b"\n", b"\r\n")):
            crlf.write_bytes(pem + more)
            self.assert_refused(self.provision(pubkey=crlf), "is not one PEM PUBLIC KEY")

    def test_provision_uds_refuses_a_board_with_no_soft_root(self):
        for board in ("atmega328p", "atmega32u4"):
            for row in ([], ROW):
                with self.subTest(board=board, row=row):
                    r = make([f"BOARD={board}", f"BUILD_DIR={self.run_dir / 'build'}", *row,
                              f"BENCH_KEY={self.key}",
                              f"BOOT_PUBKEY={public_pem(self.image_key)}",
                              "boot-provision-uds"], self.env)
                    self.assert_refused(r, f"REFUSED. {board} has no soft-root row")
        self.assert_refused(self.provision("BOOT_TIER=atecc608a", "BOOT_MEASURE=atecc608a",
                                           "BOOT_SIG=atecc608a"),
                            "has no UDS and key slots in flash")

    def test_provision_uds_leaves_a_locked_part_alone(self):
        r = self.provision()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn(f"the lock byte reads {LOCK_FACTORY}: LB1 and LB2 are unprogrammed"
                      " (programmed: BLB11 BLB12)", r.stdout)
        self.log.write_text("")
        # The operator's lock step, then the same command again.
        self.part(lock="0x0c")
        r = self.provision()
        self.assert_refused(r, "REFUSED. The lock byte reads 0x0c, with LB1 LB2 BLB11 BLB12"
                               " programmed: this part is locked")
        self.assertNotIn("a fresh UDS", r.stdout)
        # No variable of boot-flash's opens it, and one lock bit is enough.
        for lock, named, extra in (("0x0c", "LB1 LB2 BLB11 BLB12", "BOOT_FIRST_FLASH=1"),
                                   ("0x0c", "LB1 LB2 BLB11 BLB12", "BOOT_EEPROM_RESTORE=1"),
                                   ("0xfe", "LB1", "BOOT_OTA=0"), ("0xfd", "LB2", "BOOT_OTA=0")):
            with self.subTest(lock=lock, extra=extra):
                self.part(lock=lock)
                self.assert_refused(self.provision(extra),
                                    f"The lock byte reads {lock}, with {named} programmed")

    def test_provision_uds_refuses_a_part_whose_lock_byte_it_cannot_read(self):
        for lock in ("error", "", "avrdude: no", "0x", "0xzz", "0xcfg", "0xff\n0x0c"):
            with self.subTest(lock=lock):
                self.part(lock=lock)
                r = self.provision()
                self.assert_refused(r, "could not read the lock byte")
                self.assertNotIn("a fresh UDS", r.stdout)

    def test_boot_flash_uds_does_not_read_the_lock_byte(self):
        self.part(lock="error")
        r = self.flash()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(len(self.writes()), 1)

    def test_provision_uds_refuses_a_board_with_no_lock_check(self):
        def provision(*args):
            return make([*args, f"BUILD_DIR={self.run_dir / 'build'}", f"BENCH_KEY={self.key}",
                         f"BOOT_PUBKEY={public_pem(self.image_key)}", "boot-provision-uds"], self.env)
        why = "names no LB1 and LB2 in BOOT_LOCK_PROGRAMMED that make lock-check can read"
        for bits in ("", "0:LB1", "1:LB2 4:BLB11 5:BLB12"):
            with self.subTest(bits=bits):
                self.assert_refused(provision(f"BOARD={BOARD}", f"BOOT_LOCK_PROGRAMMED={bits}"), why)
        for bits in ([], ["BOOT_LOCK_PROGRAMMED=0:LB1 1:LB2"]):
            with self.subTest(board="stm32h573i-dk", bits=bits):
                self.assert_refused(provision("BOARD=stm32h573i-dk", *bits),
                                    "stm32h573i-dk has no lock check yet")
        self.assertFalse((self.run_dir / "build").exists())

    def test_provision_uds_names_lock_check_as_the_last_step(self):
        r = self.provision()
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        *_, state, last = r.stdout.splitlines()
        self.assertIn("NOT PROVISIONED until make lock-check passes", state)
        self.assertIn("lock bits LB1 LB2 BLB11 BLB12 by hand", last)
        self.assertTrue(last.endswith(
            f"then make lock-check BOARD={BOARD} ISP_PROG=usbasp ISP_PORT=usb"), last)
        # One write, the flash: the stand-in stops at any other, a lock byte's included.
        self.assertEqual(len(self.writes()), 1)

    def test_the_printed_lock_check_reads_the_part_that_was_written(self):
        # The recipes put both variables in a command line, so a port with a
        # blank in it carries its own quotes; what is printed must carry them too.
        isp = ["ISP_PROG=stk500v2", "ISP_PORT='usb:bench part'"]
        r = self.provision(*isp)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        (write,) = self.writes()
        self.assertEqual(write["isp"], ["-cstk500v2", "-Pusb:bench part"])
        printed = shlex.split(r.stdout.splitlines()[-1].split("then ")[-1])
        self.assertEqual(printed, ["make", "lock-check", f"BOARD={BOARD}", *isp])

    def test_provision_uds_refuses_a_network_programmer(self):
        for port in ("net:192.0.2.1:5555", "'net:bench host:5555'", "NET:[2001:db8::1]:5555",
                     "n\"e\"t:192.0.2.1:5555", "usb -P net:192.0.2.1:5555"):
            with self.subTest(port=port):
                r = self.provision("ISP_PROG=stk500v2", f"ISP_PORT={port}")
                self.assert_refused(r, "names a network programmer")
                self.assertNotIn("a fresh UDS", r.stdout)
                self.assert_part_untouched()

    def app(self, *lines):
        """An application whose app.mk ends in `lines`, as a make argument."""
        app = pathlib.Path(tempfile.mkdtemp(dir=self.run_dir, prefix="app-"))
        (app / "main.c").write_text("")
        (app / "app.mk").write_text("\n".join(
            ["APP_NAME := port", "APP_SRCS := main.c", *lines, ""]))
        return f"APP_DIR={app}"

    def assert_one_programmer(self, r, isp):
        """`r` wrote one image, and every avrdude it ran was given `isp`."""
        calls = self.log.with_name(self.log.name + ".calls")
        made = [json.loads(l) for l in calls.read_text().splitlines()] if calls.exists() else []
        writes = self.writes()
        calls.unlink(missing_ok=True)
        self.log.write_text("")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(len(writes), 1)
        for call in made:
            self.assertEqual([a for a in call if a[:2] in ("-c", "-P")], isp)
        return made

    def test_provision_uds_writes_the_part_whose_lock_byte_it_read(self):
        # Two programmers on this host, each on a board of its own. The lock
        # check passes on the first; an app.mk names the second for boot-flash.
        first = "ISP_PORT='usb:first $$1'"
        checked = ["-cusbasp", "-Pusb:first $1"]
        runs = []
        for line in ("boot-flash: ISP_PORT = usb:second",
                     "boot-flash: override ISP_PORT = usb:second",
                     "boot-flash: ISP_PROG = stk500v2",
                     "boot-flash: ISP_PORT = net:192.0.2.1:5555",
                     "boot-flash: override ARCH_ISP = avrdude -pm2560 -cusbasp -Pusb:second",
                     "boot-flash: override BOOT_FLASH_ISP := avrdude -pm2560 -cusbasp -Pusb:second"):
            # The first port from the command line, or from app.mk too.
            runs += [(line, (self.app(line), first)),
                     (line, (self.app(f"boot-provision-uds: {first}", line),))]
        # A port for each goal, by the goal's name.
        runs.append(("ISP_PORT by goal", (self.app("ISP_PORT = $(PORT_$@)",
                                                   "PORT_boot-provision-uds = 'usb:first $$1'",
                                                   "PORT_boot-flash = usb:second"),)))
        for line, args in runs:
            with self.subTest(line=line, args=len(args)):
                made = self.assert_one_programmer(self.provision(*args), checked)
                self.assertTrue([c for c in made if "lock:r:-:h" in c])

    def test_one_run_names_one_port_whatever_app_mk_reads_it_from(self):
        # A port chosen by $<, the goal's ELF, or by $(1), which is nobody's
        # argument here: the same one in the checks, the write and the last
        # read of a run.
        for line in ("ISP_PORT = $(PORT_$(suffix $<))",
                     "ISP_PORT = $(if $(1),$(PORT_.hex),$(PORT_.elf))"):
            app = self.app(line, "PORT_.elf = usb:first", "PORT_.hex = usb:second")
            for goal in (self.provision, self.flash):
                with self.subTest(line=line, goal=goal.__name__):
                    made = self.assert_one_programmer(goal(app), ["-cusbasp", "-Pusb:first"])
                    self.assertGreater(len(made), 1)

    def test_boot_flash_writes_with_the_port_its_own_image_names(self):
        # $< of boot-flash is the HEX, and so it is in every avrdude of it.
        app = self.app("ISP_PORT = $(PORT_$(suffix $<))",
                       "PORT_.elf = usb:first", "PORT_.hex = usb:second")
        r = make([*self.vars, app, "boot-flash"], self.env)
        self.assert_one_programmer(r, ["-cusbasp", "-Pusb:second"])
        self.assertEqual(self.flashed_images()[0].read_bytes(),
                         self.target.with_suffix(".hex").read_bytes())

    def test_no_other_variable_names_the_programmer(self):
        # BOOT_FLASH_ISP and BOOT_FLASH_ISP_FROM name nothing, whoever sets
        # them: a parent make that claims to be boot-provision-uds included.
        value = "avrdude -pm2560 -cusbasp -Pusb:other"
        var = f"BOOT_FLASH_ISP={value}"
        forged = {"BOOT_FLASH_ISP_FROM": "boot-provision-uds", "MAKELEVEL": "1"}
        for where, args, more in (
                ("command line", [var], {}),
                ("command line of a make that forges the call", [var], forged),
                ("environment, make -e", ["-e"], dict(forged, BOOT_FLASH_ISP=value)),
                ("app.mk, override", [self.app(f"override BOOT_FLASH_ISP = {value}")], forged)):
            for goal in ("boot-flash", "boot-flash-uds", "boot-provision-uds"):
                with self.subTest(where=where, goal=goal):
                    r = make([*self.vars, f"BOOT_PUBKEY={public_pem(self.image_key)}",
                              "ISP_PORT=usb:named", *args, goal], dict(self.env, **more))
                    self.assert_one_programmer(r, ["-cusbasp", "-Pusb:named"])

    def by_app_target(self, goal, *extra):
        """`goal` run as a prerequisite of a target an app.mk defines: that
        target's name is the only goal make is given."""
        app = self.app(".PHONY: app-release", f"app-release: {goal}")
        return make([*self.vars, f"BOOT_PUBKEY={public_pem(self.image_key)}", app, *extra,
                     "app-release"], self.env)

    def assert_stopped_before_the_uds(self, r, *why):
        for words in why:
            self.assert_refused(r, words)
        self.assertNotIn("a fresh UDS", r.stdout)
        self.assert_part_untouched()

    def test_a_target_of_the_application_runs_each_goal(self):
        for goal in ("boot-flash-uds", "boot-provision-uds"):
            with self.subTest(goal=goal):
                self.assert_one_programmer(self.by_app_target(goal, "ISP_PORT=usb:named"),
                                           ["-cusbasp", "-Pusb:named"])

    def test_a_target_of_the_application_opens_no_refused_row(self):
        # No refused soft row fits this part's boot section, so none links here.
        # One that did would reach the recipe: the supported row's ELF stands
        # for it, and -o has make take it as built.
        for goal in ("boot-flash-uds", "boot-provision-uds"):
            for row, why in ((["BOOT_OTA=1"],
                              f"{goal}: {BOARD}:soft:soft:p256-soft:1:0"),
                             (["BOOT_OTA=1", "BOOT_STORE=1"],
                              f"{goal}: BOOT_OTA=1 BOOT_STORE=1 is two update paths")):
                with self.subTest(goal=goal, row=row):
                    elf = pathlib.Path(make_var("$(BOOT_TARGET)", [*self.vars, *row]) + ".elf")
                    self.assertNotEqual(elf.parent, self.target.parent)
                    elf.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copy(self.target.with_suffix(".elf"), elf)
                    r = self.by_app_target(goal, *row, "-o", str(elf))
                    self.assertNotIn("flashed; image SHA-256", r.stdout)
                    self.assertNotIn("flashed, and NOT PROVISIONED", r.stdout)
                    self.assert_stopped_before_the_uds(r, why)

    def test_a_target_of_the_application_needs_the_profiles_eesave(self):
        # The board's own directory, with a profile that does not say where
        # EESAVE is.
        board = self.run_dir / "board"
        board.mkdir()
        for f in (ROOT / "boards" / BOARD).iterdir():
            (board / f.name).symlink_to(f)
        profile = board / "profile.mk"
        profile.unlink()
        profile.write_text(f"include boards/{BOARD}/profile.mk\n"
                           "undefine BOOT_EESAVE_FUSE\nundefine BOOT_EESAVE_BIT\n")
        own = [f"BOARD_DIR={board}", f"BUILD_DIR={self.run_dir / 'build'}"]
        for goal in ("boot-flash-uds", "boot-provision-uds"):
            with self.subTest(goal=goal):
                self.assert_stopped_before_the_uds(
                    self.by_app_target(goal, *own),
                    f"{goal}: boards/{BOARD}/profile.mk names no BOOT_EESAVE_FUSE/BOOT_EESAVE_BIT")

    def test_a_tmpdir_from_the_command_line_alone_is_used(self):
        env = {k: v for k, v in self.env.items() if k != "TMPDIR"}
        for run in (self.flash, self.provision):
            with self.subTest(target=run.__name__):
                self.log.write_text("")
                r = run(f"TMPDIR={self.tmpdir}", env=env)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                (write,) = self.writes()
                self.assertTrue(write["path"].startswith(f"{self.tmpdir}/tfw-uds."), write)
                self.assertEqual(list(self.tmpdir.iterdir()), [])

    def test_provision_uds_compares_with_the_bench_public_key_alone(self):
        # A release station: the bench key's public half, and no BENCH_KEY file.
        station = f"BENCH_KEY={self.run_dir / 'none.pem'}"
        self.assert_refused(self.provision(station, pubkey=public_pem(self.key)),
                            "is the bench key's public half")
        r = self.provision(station)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(len(self.writes()), 1)

    def test_provision_uds_refuses_without_the_bench_public_key(self):
        # Whether or not the private half is here to compare with.
        for key in (self.key, self.run_dir / "none.pem"):
            for pub in ("", self.run_dir / "none.pub"):
                with self.subTest(key=key.name, pub=str(pub)):
                    r = self.provision(f"BENCH_KEY={key}", f"BENCH_PUBKEY={pub}")
                    self.assert_refused(r, "BENCH_PUBKEY names no file")
                    self.assert_part_untouched()
        junk = self.run_dir / "junk.pub"
        junk.write_text("")
        self.assert_refused(self.provision(f"BENCH_PUBKEY={junk}"),
                            f"BENCH_PUBKEY={junk} is not a P-256 public key in PEM")

    def test_provision_uds_refuses_the_bench_key_here_when_the_public_one_is_another(self):
        other = public_pem(throwaway_key(self.run_dir / "other.pem"))
        self.assert_refused(self.provision(f"BENCH_PUBKEY={other}", pubkey=public_pem(self.key)),
                            "is the bench key's public half")

    def test_provision_uds_takes_the_lock_bits_from_no_variable(self):
        # LB1 and LB2 programmed, and a command line that looks for them elsewhere.
        self.part(lock="0xfc")
        for bits in ("6:LB1 7:LB2", "0:LB1 7:LB2", "6:LB1 1:LB2"):
            with self.subTest(bits=bits):
                self.assert_refused(self.provision(f"BOOT_LOCK_PROGRAMMED={bits}"),
                                    "names no LB1 and LB2 in BOOT_LOCK_PROGRAMMED")
                self.assert_part_untouched()
        self.assert_refused(self.provision("BOOT_LOCK_PROGRAMMED=0:LB1 1:LB2 6:LB1 7:LB2"),
                            "this part is locked")

    def test_provision_uds_ends_with_eesave_programmed(self):
        self.part(hfuse=HFUSE_NO_EESAVE)
        r = self.provision("BOOT_FIRST_FLASH=1")
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(json.loads(self.state.read_text())["hfuse"], HFUSE_EESAVE)

    def test_provision_uds_refuses_a_part_left_without_eesave(self):
        self.part(hfuse=HFUSE_NO_EESAVE)
        runs = [(self.provision("BOOT_EEPROM_RESTORE=1"), "EESAVE is not programmed")]
        for after, why in ((HFUSE_NO_EESAVE, "EESAVE is not programmed"),
                           ("error", "could not read hfuse back"), ("0xzz", "could not read hfuse back")):
            self.part()
            runs.append((self.provision(env=dict(
                self.env, FAKE_AVRDUDE_AFTER=json.dumps({"hfuse": after}))), why))
        for r, why in runs:
            self.assertNotEqual(r.returncode, 0, r.stdout)
            self.assertIn(why, r.stderr)
            self.assertIn("NOT PROVISIONED", r.stderr)
            self.assertNotIn("lock-check", r.stdout)
        self.assertEqual(len(self.writes()), len(runs))
        self.assertEqual(list(self.tmpdir.iterdir()), [])

    def test_a_verification_mismatch_prints_no_byte(self):
        at = self.slot[0]
        env = dict(self.env, FAKE_AVRDUDE_MISMATCH=str(at))
        for run in (self.flash, self.provision):
            with self.subTest(target=run.__name__):
                r = run(env=env)
                self.assertNotEqual(r.returncode, 0, r.stdout)
                self.assertIn("FAILED", r.stderr)
                said = [l for l in r.stderr.splitlines() if "!=" in l]
                self.assertEqual(said, ["         0x?? != 0x??",
                                        f"        device 0x?? != input 0x?? at addr 0x{at:04x} (error)"])
                self.assertNotIn("!=", r.stdout)
                # What boot-flash says of the fuse is not a flash byte.
                self.assertIn(f"hfuse={HFUSE_EESAVE}", r.stdout)

    def test_the_bench_key_file_name_is_data(self):
        ran = self.run_dir / "ran"
        self.stand_in("tfw-ran", f"#!/bin/sh\ntouch '{ran}'\n")
        name = "k'\"`tfw-ran`$(tfw-ran);tfw-ran;'.pem"
        key = self.run_dir / name
        bench = f"BENCH_KEY={self.run_dir / name}"
        out = pathlib.Path(make_var("$(SUIT_OUT)", self.vars))
        tbs = out.with_name(out.name + ".tbs")
        tbs.parent.mkdir(parents=True, exist_ok=True)
        tbs.write_bytes(bytes(48))
        self.addCleanup(tbs.unlink)
        # Here the quotes pair up, so inside a recipe's own quotes the name is a whole command.
        r = make([*self.vars, f"BENCH_KEY={self.run_dir}/k'$(tfw-ran)'.pem", "bench-sign"], self.env)
        self.assertIn(f"there is no bench key at {self.run_dir}/k'$(tfw-ran)'.pem", r.stderr)
        self.assertFalse(ran.exists())
        for goal in ("boot-flash-uds", "bench-sign"):
            r = make([*self.vars, bench, goal], self.env)
            self.assertNotEqual(r.returncode, 0, r.stdout)
            self.assertIn(f"there is no bench key at {key}", r.stderr)
        for goal in ("bench-key", "bench-key", "bench-sign", "boot-flash-uds"):
            r = make([*self.vars, bench, goal], self.env)
            self.assertEqual(r.returncode, 0, goal + r.stdout + r.stderr)
        self.assertEqual(out.with_name(out.name + ".sig").stat().st_size, 64)
        at, size = self.key_slot
        (image,) = self.flashed_images()
        mem = ihex(image)
        self.assertEqual(SPKI_P256 + bytes(mem[a] for a in range(at, at + size)), public_der(key))
        self.log.write_text("")
        pub = self.run_dir / "odd.pub"
        subprocess.run(["openssl", "pkey", "-in", str(key), "-pubout", "-out", str(pub)],
                       check=True, capture_output=True)
        self.assert_refused(self.provision(bench, pubkey=pub), "is the bench key's public half")
        self.assertFalse(ran.exists())

    def test_a_tmpdir_make_cannot_name_is_used_all_the_same(self):
        ran = self.run_dir / "ran"
        self.stand_in("tfw-ran", f"#!/bin/sh\ntouch '{ran}'\n")
        before = sorted(self.target.parent.iterdir())
        for name in ("a b", "c:d;tfw-ran $(tfw-ran)'%#"):
            tmpdir = self.run_dir / name
            tmpdir.mkdir()
            # What an unquoted path would name instead.
            beside = self.run_dir / name.split()[0]
            beside.write_text("kept")
            for run in (self.flash, self.provision):
                for fail in ("", "1"):
                    with self.subTest(name=name, target=run.__name__, fail=fail):
                        self.log.write_text("")
                        r = run(env=dict(self.env, TMPDIR=str(tmpdir), FAKE_AVRDUDE_FAIL=fail))
                        self.assertEqual(r.returncode != 0, bool(fail), r.stdout + r.stderr)
                        (write,) = self.writes()
                        self.assertTrue(write["there"])
                        self.assertTrue(write["real"].startswith(f"{tmpdir}/tfw-uds."), write)
                        self.assertEqual(list(tmpdir.iterdir()), [])
                        self.record.unlink(missing_ok=True)
                        self.assertEqual(sorted(self.target.parent.iterdir()), before)
                        self.assertEqual(beside.read_text(), "kept")
        self.assertFalse(ran.exists())

    def test_the_guide_names_one_programmer_before_the_first_isp_command(self):
        guide = (ROOT / "docs" / "device-provisioning" / "user.md").read_text()
        # The commands, each with its continuation lines.
        lines = [l.strip() for l in guide.replace("\\\n", " ").splitlines()]
        isp = [l for l in lines if l.startswith("avrdude ")]
        for op, count in ((" lfuse:r:", 1), (" eeprom:w:", 2), (" lfuse:w:", 1),
                          (" flash:w:", 2), (" lock:w:", 1)):
            self.assertEqual(len([l for l in isp if op in l]), count, op)
        for line in isp:
            self.assertRegex(line, r"^avrdude -c <isp-prog> -P <isp-port> -p ")
        makes = [l for l in lines
                 if l.startswith(("make boot-flash ", "make boot-provision-uds ", "make lock-check "))]
        self.assertEqual(len(makes), 3)
        for line in makes:
            self.assertTrue(line.endswith("ISP_PROG=<isp-prog> ISP_PORT=<isp-port>"), line)
        # What the two names stand for, and how to choose, comes before the factory read.
        self.assertLess(guide.index("**Choose the programmer"), guide.index("avrdude -c <isp-prog>"))


class BootFlashUdsCortexM(test_cortex_m_flash.Bench):
    """`make boot-provision-uds` on a board that has no lock check.

    It stops while make reads its files, so nothing is built and no key is
    read: the names below stand for files that are not there.
    """

    def assert_provision_refused(self, why, *args):
        build = pathlib.Path(self.tmp) / "build"
        r = self.make("boot-provision-uds", f"BUILD_DIR={build}", "CM_PROBE_SERIAL=SN1",
                      f"BENCH_KEY={self.tmp}/none.pem", f"BENCH_PUBKEY={self.tmp}/none.pub",
                      f"BOOT_PUBKEY={self.tmp}/none.pub", *args)
        self.assertNotEqual(r.returncode, 0, r.stdout)
        for words in ("boot-provision-uds: REFUSED.", *why):
            self.assertIn(words, r.stderr)
        self.assertNotIn("BOOT_LOCK_PROGRAMMED", r.stderr)
        self.assertFalse(build.exists())
        self.assertEqual(self.calls(), [])

    def assert_each_refused(self, boards):
        for board, reason in boards.items():
            for extra in ([], ["BOOT_LOCK_PROGRAMMED=0:LB1 1:LB2"]):
                with self.subTest(board=board, extra=extra):
                    self.assert_provision_refused((f"{board} ", *reason), f"BOARD={board}", *extra)

    def test_provision_uds_refuses_an_emulated_board_with_the_reason(self):
        self.assert_each_refused(test_lock_check.EMULATED)

    def test_provision_uds_refuses_a_development_row_with_the_reason(self):
        self.assert_each_refused(test_lock_check.DEVELOPMENT)

    def test_provision_uds_refuses_a_board_with_no_cited_protection(self):
        self.assert_each_refused(test_lock_check.NO_CHECK_YET)

    def test_provision_uds_refuses_an_esp32_board(self):
        for board in ("esp32p4-poe", "esp32-qemu"):
            with self.subTest(board=board):
                self.assert_provision_refused((f"{board} has no soft-root row",), f"BOARD={board}")

    def test_provision_uds_refuses_an_architecture_that_defines_no_refusal(self):
        self.assert_provision_refused(
            ("does not define ARCH_LOCK_OPEN_REFUSED",), f"BOARD={BOARD}",
            test_lock_check.arch_file(self.tmp, "undefine ARCH_LOCK_OPEN_REFUSED"))

    def test_provision_uds_takes_the_reason_from_no_caller(self):
        self.env["ARCH_LOCK_OPEN_REFUSED"] = ""
        for board in {**test_lock_check.EMULATED, **test_lock_check.DEVELOPMENT,
                      **test_lock_check.NO_CHECK_YET}:
            for extra in ("ARCH_LOCK_OPEN_REFUSED=", "-e"):
                with self.subTest(board=board, extra=extra):
                    self.assert_provision_refused(("mk/arch/cortex-m.mk",), f"BOARD={board}", extra)


class BootFlashUdsCortexMWrite(test_cortex_m_flash.Bench):
    """`make boot-flash-uds` on a Cortex-M board, as far as the write."""

    def setUp(self):
        super().setUp()
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)
        # The patch needs the toolchain's objcopy; the stand-in only copies.
        os.unlink(os.path.join(self.bin, "arm-none-eabi-objcopy"))
        for tool in ("arm-none-eabi-gcc", "arm-none-eabi-objcopy"):
            if shutil.which(tool) is None:
                raise AssertionError(f"{tool} is not on PATH: this test builds tfw-boot, so it "
                                     "runs in the toolchain image (scripts/in-toolchain-image.sh)")
        self.tmpdir = pathlib.Path(self.tmp) / "tmpdir"
        self.tmpdir.mkdir()
        self.env["TMPDIR"] = str(self.tmpdir)
        self.build = pathlib.Path(self.tmp) / "build"
        key = throwaway_key(pathlib.Path(self.tmp) / "keys" / "k.pem")
        self.vars = ["BOARD=stm32h573i-dk", f"BUILD_DIR={self.build}", f"BENCH_KEY={key}",
                     "CM_PROBE_SERIAL=SN1", f"CM_RECORD_DIR={self.records}"]
        for goal in ("board-record", "boot-bench"):
            r = self.make(goal, *self.vars)
            self.assertEqual(r.returncode, 0, r.stdout[-2000:] + r.stderr[-2000:])

    def test_the_probe_is_given_the_patched_image_and_reads_it_back(self):
        base = test_cortex_m_flash.BOARDS["stm32h573i-dk"]["base"]
        before = len(self.calls())
        r = self.make("boot-flash-uds", *self.vars)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn("read back equal", r.stdout)

        # One write at the boot region's base, and one read of it back.
        with open(self.env["FAKE_MEM"], encoding="utf-8") as f:
            written = bytes.fromhex(json.load(f)[str(int(base, 0))])
        write, read = self.calls()[before:]
        given = re.fullmatch(rf".* -d (\S+) {base} -v", write)
        self.assertIsNotNone(given, write)
        self.assertEqual(pathlib.Path(given[1]).parents[1], self.tmpdir)
        self.assertTrue(read.endswith(f" -u {base} {len(written)} {given[1]}.readback"), read)

        # The bench image with a UDS in its slot, a gap as erased flash.
        bench = pathlib.Path(make_var("$(BOOT_BENCH)", self.vars) + ".hex")
        at, size = symbol(make_var("$(ARCH_NM)", self.vars), bench.with_suffix(".elf"), "uds_slot")
        image, at = ihex(bench), at - int(base, 0)
        plain = bytes(image.get(a, 0xFF) for a in range(int(base, 0), max(image) + 1))
        self.assertEqual(size, 32)
        self.assertEqual(plain[at:at + size], b"\xff" * size)
        self.assertNotIn(written[at:at + size], (b"\xff" * size, b"\0" * size))
        self.assertEqual(written[:at] + plain[at:at + size] + written[at + size:], plain)

        self.assertEqual(list(self.tmpdir.iterdir()), [])
        self.assertEqual(list(self.build.rglob("*.flash.*")), [])

    def test_a_read_back_that_differs_fails_and_leaves_nothing(self):
        self.env["FAKE_CORRUPT"] = test_cortex_m_flash.BOARDS["stm32h573i-dk"]["base"]
        r = self.make("boot-flash-uds", *self.vars)
        self.assertNotEqual(r.returncode, 0, r.stdout)
        self.assertIn("boot-flash-uds: READ-BACK MISMATCH", r.stderr)
        self.assertIn("boot-flash-uds: FAILED.", r.stderr)
        self.assertEqual(list(self.tmpdir.iterdir()), [])


if __name__ == "__main__":
    unittest.main()
