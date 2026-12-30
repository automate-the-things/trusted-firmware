# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""Tests for avr-stack-depth.py (#55): run by `make scripts-test`.

Each fixture is a small image in `avr-objdump -f -h -t -d`'s format: a
vector table, the C runtime's start calling main, main, the functions it
calls and an interrupt handler. Static data ends at 0x200 and __stack is
0x2ff, so the stack has 256 bytes.
"""

import contextlib
import importlib.util
import io
import os
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))

spec = importlib.util.spec_from_file_location("avr_stack_depth", os.path.join(HERE, "avr-stack-depth.py"))
asd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(asd)

FOUR_BYTE = ("call", "jmp", "lds", "sts")

# A frame of n bytes, allocated and released the way avr-gcc does it.
def frame(n):
    sub = [f"sbiw r28, 0x{n:02x}"] if n < 64 else [f"subi r28, 0x{n & 0xFF:02x}", f"sbci r29, 0x{n >> 8:02x}"]
    return ["push r28", "push r29", "in r28, 0x3d", "in r29, 0x3e"] + sub + [
            "in r0, 0x3f", "cli", "out 0x3e, r29", "out 0x3f, r0", "out 0x3d, r28"]


def unframe(n):
    add = [f"adiw r28, 0x{n:02x}"] if n < 64 else [f"subi r28, 0x{-n & 0xFF:02x}", f"sbci r29, 0x{(-n >> 8) & 0xFF:02x}"]
    return add + ["in r0, 0x3f", "cli", "out 0x3e, r29", "out 0x3f, r0",
            "out 0x3d, r28", "pop r29", "pop r28"]


def image(funcs, table=None, isr="isr"):
    """The dump of an image holding funcs, a list of (name, instructions).

    An instruction naming a function after call/jmp/rjmp is resolved to its
    address; table, a list of function names, becomes a PROGMEM object TABLE
    of 3-byte records (id, then the word address of the function)."""
    vectors = [("__vectors", ["jmp __ctors_end", f"jmp {isr}"])]
    start = [("__ctors_end", ["call main", "cli", "rjmp __ctors_end"])]
    layout = vectors + start + list(funcs)
    addr = 0
    where = {}
    placed = []
    table_at = None
    for name, body in layout:
        where[name] = addr
        sizes = [4 if b.split()[0] in FOUR_BYTE else 2 for b in body]
        placed.append((name, addr, body, sizes))
        addr += sum(sizes)
        if name == "__ctors_end" and table:
            table_at = addr
            addr += 3 * len(table) + (3 * len(table)) % 2
    lines = ["", "fixture.elf:     file format elf32-avr", "architecture: avr:5, flags 0x00000112:", "",
             "Sections:", "Idx Name          Size      VMA       LMA       File off  Algn",
             f"  0 .text         {addr:08x}  00000000  00000000  00000094  2**1",
             "                  CONTENTS, ALLOC, LOAD, READONLY, CODE",
             "  1 .bss          00000100  00800100  00800100  00000000  2**0",
             "                  ALLOC",
             "  2 .handoff      00000070  00800300  00800300  00000000  2**0",
             "                  ALLOC",
             "", "SYMBOL TABLE:",
             "000002ff g       *ABS*\t00000000 __stack"]
    for name, at, _b, sizes in placed:
        kind = "g     F" if name not in ("__vectors", "__ctors_end") else "g      "
        lines.append(f"{at:08x} {kind} .text\t{sum(sizes):08x} {name}")
    if table_at is not None:
        lines.append(f"{table_at:08x} l     O .text\t{3 * len(table):08x} TABLE")
    lines += ["", "", "Disassembly of section .text:", ""]
    for name, at, body, sizes in placed:
        lines.append(f"{at:08x} <{name}>:")
        for insn, size in zip(body, sizes):
            op, _, rest = insn.partition(" ")
            if op in ("call", "jmp", "rjmp", "rcall") and rest in where:
                t = where[rest]
                rest = f"0x{t:x}\t; 0x{t:x} <{rest}>" if op in ("call", "jmp") else f".+0\t; 0x{t:x} <{rest}>"
            raw = " ".join(["00"] * size)
            lines.append(f"{at:8x}:\t{raw:<12}\t{op}\t{rest}".rstrip())
            at += size
        if name == "__ctors_end" and table_at is not None:
            raw = []
            for fn in table:
                word = where[fn] // 2
                raw += [0x01, word & 0xFF, word >> 8]
            lines.append("")
            lines.append(f"{table_at:08x} <TABLE>:")
            lines.append(f"{table_at:8x}:\t" + " ".join(f"{b:02x}" for b in raw) + "     ......")
        lines.append("")
    return "\n".join(lines) + "\n"


LEAF = ("leaf", ["push r16", "push r17", "push r28", "push r29", "pop r29", "pop r28", "pop r17", "pop r16", "ret"])
ISR = ("isr", ["push r1", "push r0", "push r24", "pop r24", "pop r0", "pop r1", "reti"])


def main_calling(callee, n=20, extra=()):
    return ("main", frame(n) + list(extra) + [f"call {callee}"] + unframe(n) + ["ret"])


def run(dump, *args):
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as fh:
        fh.write(dump)
    out, err = io.StringIO(), io.StringIO()
    try:
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = asd.main(["--dump", fh.name, *args])
    finally:
        os.unlink(fh.name)
    return rc, out.getvalue(), err.getvalue()


class StackDepth(unittest.TestCase):
    def test_a_path_that_fits(self):
        r = asd.measure(image([main_calling("leaf"), LEAF, ISR]))
        # main: 2 pushes + a 20-byte frame; leaf: 4 pushes; start's call to
        # main and main's to leaf: 2 return addresses each.
        self.assertEqual(r["main"][0], 2 + 22 + 2 + 4)
        self.assertEqual([f.name for f, _ in r["main"][1] if isinstance(f, asd.Function)],
                         ["__ctors_end", "main", "leaf"])
        self.assertEqual(r["available"], 256)
        rc, out, _ = run(image([main_calling("leaf"), LEAF, ISR]))
        self.assertEqual(rc, 0)
        self.assertIn("deepest 35, left 221", out)
        self.assertIn("  leaf ", out)

    def test_a_path_that_does_not_fit(self):
        # 2 + (2 + 250) + 2 + 4 on main's path, 5 for the interrupt: 265.
        rc, out, err = run(image([main_calling("leaf", n=250), LEAF, ISR]))
        self.assertEqual(rc, 1, out + err)
        self.assertIn("deepest 265, left -9", out)
        self.assertIn("STACK BUDGET EXCEEDED", err)
        rc, out, err = run(image([main_calling("leaf", n=241), LEAF, ISR]))
        self.assertEqual(rc, 0, out + err)
        self.assertIn("left 0 ", out)

    def test_least_margin(self):
        rc, _, _ = run(image([main_calling("leaf"), LEAF, ISR]), "--min-left", "222")
        self.assertEqual(rc, 1)
        rc, _, _ = run(image([main_calling("leaf"), LEAF, ISR]), "--min-left", "221")
        self.assertEqual(rc, 0)

    def test_an_unlisted_indirect_call_is_an_error(self):
        dump = image([main_calling("leaf", extra=["icall"]), LEAF, ISR])
        with self.assertRaisesRegex(asd.StackError, "main: indirect call with no entry"):
            asd.measure(dump, table={})
        # Through the script's own table, which has no entry for this one.
        dispatch = ("dispatch", ["push r16", "icall", "pop r16", "ret"])
        rc, _, err = run(image([main_calling("dispatch"), dispatch, LEAF, ISR]))
        self.assertEqual(rc, 1)
        self.assertIn("dispatch: indirect call with no entry in INDIRECT (icall at 0x", err)

    def test_a_listed_indirect_call_follows_its_targets(self):
        deep = ("deep", frame(0x30) + unframe(0x30) + ["ret"])
        dump = image([main_calling("leaf", extra=["icall"]), LEAF, deep, ISR])
        r = asd.measure(dump, table={"main": (1, ("deep",), "")})
        self.assertEqual(r["main"][0], 2 + 22 + 2 + 2 + 0x30)
        with self.assertRaisesRegex(asd.StackError, "lists 2 indirect site"):
            asd.measure(dump, table={"main": (2, ("deep",), "")})

    def test_an_indirect_call_through_a_table(self):
        deep = ("deep", frame(0x30) + unframe(0x30) + ["ret"])
        dump = image([main_calling("leaf", extra=["icall"]), LEAF, deep, ISR], table=["leaf", "deep"])
        r = asd.measure(dump, table={"main": (1, (asd.Table("TABLE", 3, 1),), "")})
        self.assertEqual(r["main"][0], 2 + 22 + 2 + 2 + 0x30)

    def test_recursion_is_an_error(self):
        loop = ("leaf", ["push r16", "call main", "pop r16", "ret"])
        with self.assertRaisesRegex(asd.StackError, "recursion: main -> leaf -> main"):
            asd.measure(image([main_calling("leaf"), loop, ISR]))

    def test_the_deepest_interrupt_is_added(self):
        isr = ("isr", ["push r1", "push r0", "call leaf", "pop r0", "pop r1", "reti"])
        r = asd.measure(image([main_calling("leaf"), LEAF, isr]))
        # The handler's return address, its 2 pushes, its call to leaf.
        self.assertEqual(r["isr"][0], 2 + 2 + 2 + 4)
        self.assertEqual(r["isr"][2].name, "isr")
        rc, out, _ = run(image([main_calling("leaf"), LEAF, isr]))
        self.assertIn("deepest 40,", out)

    def test_an_interrupt_that_enables_interrupts_is_an_error(self):
        isr = ("isr", ["push r1", "sei", "pop r1", "reti"])
        with self.assertRaisesRegex(asd.StackError, "enables interrupts"):
            asd.measure(image([main_calling("leaf"), LEAF, isr]))

    def test_a_sei_off_the_handlers_deepest_path_is_an_error(self):
        # leaf is the deeper call; the sei is in the shallower one, or below it.
        isr = ("isr", ["call enable", "call leaf", "reti"])
        enable = ("enable", ["sei", "ret"])
        with self.assertRaisesRegex(asd.StackError, "isr: an interrupt handler enables interrupts"):
            asd.measure(image([main_calling("leaf"), LEAF, enable, isr]))
        via = ("isr", ["call mid", "call leaf", "reti"])
        with self.assertRaisesRegex(asd.StackError, "isr: an interrupt handler enables interrupts"):
            asd.measure(image([main_calling("leaf"), LEAF, ("mid", ["call enable", "ret"]), enable, via]))

    def test_a_sei_only_main_reaches_is_not_an_error(self):
        r = asd.measure(image([main_calling("leaf", extra=["call enable"]), LEAF, ("enable", ["sei", "ret"]), ISR]))
        self.assertEqual(r["isr"][2].name, "isr")

    def test_an_sp_write_it_cannot_size_is_an_error(self):
        alloca = ("leaf", ["in r24, 0x3d", "in r25, 0x3e", "sub r24, r22", "out 0x3e, r25", "out 0x3d, r24", "ret"])
        with self.assertRaisesRegex(asd.StackError, "SP written"):
            asd.measure(image([main_calling("leaf"), alloca, ISR]))


if __name__ == "__main__":
    unittest.main()
