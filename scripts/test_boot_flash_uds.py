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
import shlex
import shutil
import stat
import subprocess
import tempfile
import unittest

from test_bench_key import (BOARD, ROW, SPKI_P256, ihex, make, make_var, public_der,
                            require_avr_gcc, sha256, symbol, throwaway_key)

# The stand-in. $FAKE_AVRDUDE_STATE holds the fuses and the lock byte, "error"
# for one that cannot be read; a flash write copies its file to
# $FAKE_AVRDUDE_FLASHED/<n>.hex, unless $FAKE_AVRDUDE_FAIL is set, and logs the
# programmer and whether the file was there to $FAKE_AVRDUDE_LOG.
FAKE_AVRDUDE = r'''#!/usr/bin/env python3
import json, os, shutil, sys
args = sys.argv[1:]
with open(os.environ["FAKE_AVRDUDE_STATE"]) as f:
    state = json.load(f)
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
                                "isp": [a for a in args if a[:2] in ("-c", "-P")]}) + "\n")
        if os.environ.get("FAKE_AVRDUDE_FAIL"):
            print("avrdude: stand-in: flash write failed", file=sys.stderr)
            sys.exit(1)
        out = os.environ["FAKE_AVRDUDE_FLASHED"]
        shutil.copy(path, os.path.join(out, f"{len(os.listdir(out))}.hex"))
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
                    f"BENCH_KEY={cls.key}"]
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
                        FAKE_AVRDUDE_FLASHED=str(self.flashed))
        self.record.unlink(missing_ok=True)

    def stand_in(self, name, text):
        """`text` as the program `name`, first on PATH."""
        fake = self.run_dir / "bin" / name
        fake.write_text(text)
        fake.chmod(fake.stat().st_mode | stat.S_IXUSR)

    def part(self, hfuse=HFUSE_EESAVE, lock=LOCK_FACTORY):
        self.state.write_text(json.dumps({"hfuse": hfuse, "lock": lock}))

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
        self.assertIn("REFUSED", r.stderr)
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
                self.assert_refused(provision("BOARD=stm32h573i-dk", *bits), why)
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
        isp = ["ISP_PROG=stk500v2", "ISP_PORT='net:bench host:5555'"]
        r = self.provision(*isp)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        (write,) = self.writes()
        self.assertEqual(write["isp"], ["-cstk500v2", "-Pnet:bench host:5555"])
        printed = shlex.split(r.stdout.splitlines()[-1].split("then ")[-1])
        self.assertEqual(printed, ["make", "lock-check", f"BOARD={BOARD}", *isp])


if __name__ == "__main__":
    unittest.main()
