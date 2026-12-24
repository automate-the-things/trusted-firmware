# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Tests of scripts/tfm-secure-check.sh, the TF-M secure build's size check
(row #608, slice 7): a stub readelf prints program headers, and a link map
beside each image names the regions they are checked against."""

import os
import subprocess
import tempfile
import textwrap
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "tfm-secure-check.sh")

# The shape of GNU ld's map: the regions, then the memory map.
MAP = textwrap.dedent("""\
    Archive member included to satisfy reference by file (symbol)

    Memory Configuration

    Name             Origin             Length             Attributes
    FLASH            0x0c014400         0x00001000         xr
    VENEERS          0x0c015400         0x00000100         xr
    RAM              0x30000000         0x00000800         xrw
    *default*        0x00000000         0xffffffff

    Linker script and memory map

    LOAD something.o
    FLASH            0x0c099999         0x00000010
    """)


def headers(*loads):
    """readelf -lW output with one LOAD line per (vaddr, paddr, filesz, memsz),
    or (vaddr, paddr, filesz, memsz, offset): the file offset is 0x10000 unless
    given."""
    lines = [
        "",
        "Elf file type is EXEC (Executable file)",
        "Entry point 0xc014401",
        "There are 3 program headers, starting at offset 52",
        "",
        "Program Headers:",
        "  Type           Offset   VirtAddr   PhysAddr   FileSiz MemSiz  Flg Align",
    ]
    for load in loads:
        vaddr, paddr, filesz, memsz = load[:4]
        offset = load[4] if len(load) > 4 else 0x10000
        lines.append(
            f"  LOAD           {offset:#08x} {vaddr:#010x} {paddr:#010x} {filesz:#07x} {memsz:#07x} RW  0x10000"
        )
    lines.append("  GNU_STACK      0x000000 0x00000000 0x00000000 0x00000 0x00000 RW  0x10")
    return "\n".join(lines) + "\n"


def sections(*secs):
    """readelf -SW output with one line per (name, type, addr, off, size, flags)."""
    lines = [
        "There are 4 section headers, starting at offset 0x1234:",
        "",
        "Section Headers:",
        "  [Nr] Name              Type            Addr     Off    Size   ES Flg Lk Inf Al",
        "  [ 0]                   NULL            00000000 000000 000000 00      0   0  0",
    ]
    for i, (name, typ, addr, off, size, flags) in enumerate(secs, 1):
        lines.append(
            f"  [{i:2}] {name:<17} {typ:<15} {addr:08x} {off:06x} {size:06x} 00 {flags:>3}  0   0  4"
        )
    lines.append(f"  [{len(secs) + 1:2}] .comment          PROGBITS        00000000 000000 000010 01  MS  0   0  1")
    return "\n".join(lines) + "\n"


# GNU ld's map of BL2 on the STM32H573I-DK (TF-M v2.3.1): its first region is
# NVMCNT at 0x0c00e000, above the secure flash base 0x0c000000.
BL2_MAP = textwrap.dedent("""\
    Memory Configuration

    Name             Origin             Length             Attributes
    FLASH_NVMCNT     0x0c00e000         0x00002000         xr
    FLASH            0x0c010000         0x00018000         xr
    RAM              0x30000000         0x00010000         xrw
    *default*        0x00000000         0xffffffff

    Linker script and memory map
    """)


class TfmSecureCheck(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        self.readelf = os.path.join(self.dir, "readelf")
        self.axf = os.path.join(self.dir, "tfm_s.axf")

    def tearDown(self):
        self.tmp.cleanup()

    def image(self, out, mapped=MAP, axf=None, secs=""):
        axf = axf or self.axf
        with open(axf, "w") as f:
            f.write("elf")
        if mapped is not None:
            with open(axf[: -len(".axf")] + ".map", "w") as f:
                f.write(mapped)
        hdr = axf + ".hdr"
        with open(hdr, "w") as f:
            f.write(out)
        with open(axf + ".sec", "w") as f:
            f.write(secs)
        # The stub prints the program or section headers of the image it is
        # given.
        with open(self.readelf, "w") as f:
            f.write('#!/bin/sh\ncase $1 in\n-lW) cat "$2.hdr" ;;\n-SW) cat "$2.sec" ;;\n*) exit 9 ;;\nesac\n')
        os.chmod(self.readelf, 0o755)
        return axf

    def run_check(self, *axfs):
        env = dict(os.environ, READELF=self.readelf)
        return subprocess.run(
            ["bash", SCRIPT, *(axfs or (self.axf,))],
            capture_output=True, text=True, env=env, check=False,
        )

    def test_within_every_region_passes(self):
        # code in flash; .data loaded from flash, run in RAM; .bss in RAM.
        self.image(headers(
            (0x0C014400, 0x0C014400, 0xC00, 0xC00),
            (0x30000000, 0x0C015000, 0x100, 0x100),
            (0x30000100, 0x30000100, 0x0, 0x700),
            (0x0C015400, 0x0C015400, 0x20, 0x20),
        ))
        r = self.run_check()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("FLASH", r.stdout)
        self.assertIn("3328 of     4096", r.stdout)  # 0xC00 + 0x100 .data image
        self.assertIn("2048 of     2048", r.stdout)  # RAM exactly full
        self.assertIn("VENEERS", r.stdout)

    def test_flash_over_its_region_fails(self):
        self.image(headers(
            (0x0C014400, 0x0C014400, 0xF80, 0xF80),
            (0x30000000, 0x0C015380, 0x100, 0x100),
        ))
        r = self.run_check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("FLASH uses 4224 bytes, over its 4096", r.stderr)

    def test_ram_over_its_region_fails(self):
        self.image(headers(
            (0x0C014400, 0x0C014400, 0x100, 0x100),
            (0x30000000, 0x30000000, 0x0, 0x801),
        ))
        r = self.run_check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("RAM uses 2049 bytes, over its 2048", r.stderr)

    def test_segment_outside_every_region_fails(self):
        self.image(headers((0x20000000, 0x20000000, 0x10, 0x10)))
        r = self.run_check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("outside every region", r.stderr)

    def test_elf_headers_below_the_first_region_pass(self):
        # BL2 as CI linked it: ld puts the ELF headers in the first LOAD
        # segment, at file offset 0 and the page base 0x0c000000; the first
        # section, in FLASH_NVMCNT, is 0xe000 bytes into the segment.
        bl2 = os.path.join(self.dir, "bl2.axf")
        self.image(headers(
            (0x0C000000, 0x0C000000, 0xE010, 0xE010, 0x0),
            (0x0C010000, 0x0C010000, 0x8000, 0x8000),
            (0x30000000, 0x30000000, 0x0, 0x1000),
        ), mapped=BL2_MAP, axf=bl2, secs=sections(
            (".bl2_nvmcnt", "PROGBITS", 0x0C00E000, 0xE000, 0x10, "A"),
            (".text", "PROGBITS", 0x0C010000, 0x10000, 0x8000, "AX"),
            (".bss", "NOBITS", 0x30000000, 0x18000, 0x1000, "WA"),
        ))
        r = self.run_check(bl2)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertRegex(r.stdout, r"FLASH_NVMCNT +16 of +8192")
        self.assertRegex(r.stdout, r"FLASH +32768 of +98304")

    def test_headers_only_segment_is_not_counted(self):
        # A segment at file offset 0 that holds no section is all headers.
        self.image(headers(
            (0x0C000000, 0x0C000000, 0x200, 0x200, 0x0),
            (0x0C014400, 0x0C014400, 0x10, 0x10),
        ), secs=sections((".text", "PROGBITS", 0x0C014400, 0x10000, 0x10, "AX")))
        r = self.run_check()
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_section_below_every_region_still_fails(self):
        # Bytes of a section at the page base are flashed: still outside.
        bl2 = os.path.join(self.dir, "bl2.axf")
        self.image(headers((0x0C000000, 0x0C000000, 0xE010, 0xE010, 0x0)),
                   mapped=BL2_MAP, axf=bl2, secs=sections(
                       (".vectors", "PROGBITS", 0x0C000100, 0x100, 0x10, "AX")))
        r = self.run_check(bl2)
        self.assertEqual(r.returncode, 1)
        self.assertIn("a segment loads at 0x0c000100, outside every region", r.stderr)

    def test_missing_map_fails(self):
        self.image(headers((0x0C014400, 0x0C014400, 0x10, 0x10)), mapped=None)
        r = self.run_check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("no link map", r.stderr)

    def test_map_without_regions_fails(self):
        self.image(headers((0x0C014400, 0x0C014400, 0x10, 0x10)),
                   mapped="Linker script and memory map\n")
        r = self.run_check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("names no memory region", r.stderr)

    def test_missing_image_fails(self):
        self.image(headers((0x0C014400, 0x0C014400, 0x10, 0x10)))
        r = self.run_check(os.path.join(self.dir, "bl2.axf"))
        self.assertEqual(r.returncode, 1)
        self.assertIn("no image", r.stderr)

    def test_no_load_segment_fails(self):
        self.image(headers())
        r = self.run_check()
        self.assertEqual(r.returncode, 1)
        self.assertIn("no LOAD segment", r.stderr)

    def test_every_image_is_checked(self):
        # bl2 over, tfm_s within: both are reported and the check fails.
        ok = headers((0x0C014400, 0x0C014400, 0x10, 0x10))
        self.image(ok)
        bl2 = self.image(headers((0x0C014400, 0x0C014400, 0x1001, 0x1001)),
                         axf=os.path.join(self.dir, "bl2.axf"))
        r = self.run_check(bl2, self.axf)
        self.assertEqual(r.returncode, 1)
        self.assertIn("bl2.axf: FLASH uses 4097", r.stderr)
        self.assertIn("tfm_s.axf FLASH", r.stdout)


if __name__ == "__main__":
    unittest.main()
