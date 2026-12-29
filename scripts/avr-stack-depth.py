#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""The deepest stack an AVR image can use, read from its linked ELF.

    avr-stack-depth.py [--objdump TOOL] [--min-left N] IMAGE.elf
    avr-stack-depth.py [--min-left N] --dump DUMP.txt

The image is read through `avr-objdump -f -h -t -d` (or that tool's output
saved in DUMP.txt, which is how the tests feed it small fixtures). From it:

  * the functions: the code symbols (F-flagged, global or weak) and every
    call target, each running to the next one; data objects in .text are
    skipped;
  * each function's frame: every push it makes (summed over its whole body,
    so a push in one branch counts even when another branch is taken), a
    call to the next instruction (`rcall .+0`, which reserves a return
    address's bytes), and the largest frame it allocates by writing SP from
    Y after a subtraction (`in r28/r29, SP`, `sbiw`/`subi`+`sbci`, `out SP`);
    an SP write the script cannot read is an error;
  * the call graph: a call costs the return address (2 bytes, 3 on a part
    with a 3-byte PC); a jump or branch out of a function, or a body that
    runs into the next function, costs none; a jump to address 0 is a reset;
  * an indirect call or jump (icall, ijmp, eicall, eijmp, and a call or jump
    to libgcc's __tablejump2__) is followed only through INDIRECT below: a
    reachable site with no entry is an error, never skipped;
  * recursion is an error;
  * the root is the reset vector's target; to its deepest path is added the
    deepest interrupt handler (the other vectors' targets), its return
    address and its own calls included. A handler that enables interrupts
    (sei), itself or in any function it can reach, could nest, which this
    model does not count: an error.

The stack is what the image leaves it: from __stack (the linker's symbol,
mk/arch/avr.mk) down to the end of static data (the highest end of the
allocated data-space sections below __stack). The script prints the deepest
path, function by function, and the bytes left, and exits 1 when they fall
below --min-left (default 0) or when the image cannot be read as above.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys

# Each function that makes an indirect call or jump: how many such sites it
# has, what they can reach, and why. A function's name matches with or without
# GCC's clone suffixes (.isra.0, .constprop.0, .part.0, ...). A target is a
# function name, matching every function with that base name, or
# Table(object, stride, offset): every function pointer the image's data
# object of that name holds, one per record of `stride` bytes at `offset`, so
# the targets are the ones the linked table carries, never a list kept beside
# it. A target that is the function itself is a jump inside it (a switch
# table), not a call.
class Table(tuple):
    def __new__(cls, obj: str, stride: int, offset: int):
        return super().__new__(cls, (obj, stride, offset))


INDIRECT: dict[str, tuple[int, tuple, str]] = {
    # src/core/dispatch.c's run(), inlined into main: e.fn(r, w), the handler
    # its PROGMEM TABLE (src/core/commands.def) holds for the command, a
    # tfw_cmd_entry_t of id (1 byte), fn (2), min_payload and max_payload.
    "main": (1, (Table("TABLE", 5, 1),), "the command dispatcher's handler"),
    "run": (1, (Table("TABLE", 5, 1),), "the command dispatcher's handler"),
    "tfw_dispatch": (1, (Table("TABLE", 5, 1),), "the command dispatcher's handler"),
    # src/caps/tmpl.c: e->hash_put(e->hash, b), which only
    # src/caps/tmpl_digest.c's tfw_emit_hash sets, to its put().
    "tfw_emit_put": (1, ("put",), "the template walker's hash hook"),
}

DATA_BASE = 0x800000
RESET_ADDRESS = 0

# An instruction line (address, bytes, a tab, the mnemonic and operands) or a
# data line (address, up to 16 bytes, two or more spaces, their ASCII).
_INSN = re.compile(r"^\s*([0-9a-f]+):\t((?:[0-9a-f]{2} ?)+?)(?:\s*\t(\S+)\s*(.*)|\s{2,}.*)?$")
_LABEL = re.compile(r"^([0-9a-f]+) <(.+)>:$")
_SYM = re.compile(r"^([0-9a-f]{8}) (.{7}) (\S+)\t([0-9a-f]{8}) (?:\.hidden )?(\S+)$")
_SECT = re.compile(r"^\s*\d+ (\S+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+[0-9a-f]+\s+[0-9a-f]+\s+2\*\*\d+$")
_ARCH = re.compile(r"^architecture: avr:(\d+)")
_TARGET_COMMENT = re.compile(r";\s*0x([0-9a-f]+)")
_TABLEJUMP = ("__tablejump2__", "__tablejump__", "__tablejump_elpm__")
_SP_LO, _SP_HI = "0x3d", "0x3e"
_ABSOLUTE = "absolute"
# Instructions whose first operand is not a register they write.
_NOT_DEST = {"cp", "cpc", "cpi", "cpse", "tst", "sbrc", "sbrs", "bst", "push", "out", "st", "std", "sts"}


class StackError(Exception):
    pass


def base_name(name: str) -> str:
    return name.split(".", 1)[0] if not name.startswith(".") else name


class Insn:
    __slots__ = ("addr", "op", "args")

    def __init__(self, addr: int, op: str, args: str):
        self.addr, self.op, self.args = addr, op, args

    def operands(self) -> list[str]:
        return [a.strip() for a in self.args.split(";", 1)[0].split(",") if a.strip()]

    def target(self) -> int | None:
        m = _TARGET_COMMENT.search(self.args)
        if m:
            return int(m.group(1), 16)
        ops = self.operands()
        if ops and ops[0].startswith("0x"):
            return int(ops[0], 16)
        return None


class Image:
    def __init__(self, text: str):
        self.arch = 0
        self.sections: list[tuple[str, int, int, str]] = []
        self.symbols: list[tuple[int, str, str, int, str]] = []
        self.insns: list[Insn] = []
        self.bytes: dict[int, int] = {}
        lines = text.splitlines()
        for i, line in enumerate(lines):
            m = _ARCH.match(line)
            if m:
                self.arch = int(m.group(1))
                continue
            m = _SECT.match(line)
            if m:
                flags = lines[i + 1] if i + 1 < len(lines) else ""
                self.sections.append((m.group(1), int(m.group(2), 16), int(m.group(3), 16), flags))
                continue
            m = _SYM.match(line)
            if m:
                self.symbols.append((int(m.group(1), 16), m.group(2), m.group(3), int(m.group(4), 16), m.group(5)))
                continue
            m = _INSN.match(line)
            if m:
                addr = int(m.group(1), 16)
                for n, byte in enumerate(m.group(2).split()):
                    self.bytes[addr + n] = int(byte, 16)
                if m.group(3):
                    self.insns.append(Insn(addr, m.group(3), (m.group(4) or "").strip()))
        if not self.insns:
            raise StackError("no disassembly in the input")
        self.insns.sort(key=lambda x: x.addr)
        self.ret_bytes = 3 if self.arch in (6, 106, 107) else 2

    def symbol(self, name: str) -> int:
        for value, _flags, _sect, _size, sname in self.symbols:
            if sname == name:
                return value
        raise StackError(f"the image has no symbol {name}")

    def pointers(self, t: Table) -> list[int]:
        """The byte addresses of the function pointers data object t holds."""
        obj, stride, offset = t
        found = [(value, size) for value, flags, _s, size, name in self.symbols
                 if name == obj and "O" in flags and value < DATA_BASE]
        if len(found) != 1:
            raise StackError(f"the image has {len(found)} program-memory objects named {obj}, not one")
        value, size = found[0]
        if size == 0 or size % stride:
            raise StackError(f"{obj} is {size} bytes, not whole records of {stride}")
        out = []
        for rec in range(value, value + size, stride):
            lo, hi = self.bytes.get(rec + offset), self.bytes.get(rec + offset + 1)
            if lo is None or hi is None:
                raise StackError(f"{obj}: no bytes for the pointer at 0x{rec + offset:x} in the disassembly")
            out.append(((hi << 8) | lo) * 2)
        return out

    def static_end(self, stack: int) -> int:
        """First data-space address above the static data below the stack."""
        ends = [vma + size for _n, size, vma, flags in self.sections
                if "ALLOC" in flags and vma >= DATA_BASE and vma - DATA_BASE <= stack]
        if not ends:
            raise StackError("the image has no data-space section below __stack")
        return max(ends) - DATA_BASE


class Function:
    def __init__(self, name: str, start: int):
        self.name, self.start = name, start
        self.insns: list[Insn] = []
        self.frame = 0
        self.edges: list[tuple[int, int, str]] = []  # (target addr, return bytes, how)
        self.indirect: list[Insn] = []
        self.tablejumps = 0
        self.sei = False


def split_functions(img: Image) -> list[Function]:
    code_secs = [(vma, vma + size) for name, size, vma, flags in img.sections
                 if "CODE" in flags and vma < DATA_BASE]
    data = []
    # Several names at one address: a function symbol first, then a global
    # over a weak one (__bad_interrupt over the __vector_N aliased to it).
    ranked: dict[int, tuple] = {}
    for value, flags, sect, size, name in img.symbols:
        if value >= DATA_BASE or sect in ("*ABS*", "*UND*") or not sect.startswith(".") or "d" in flags:
            continue
        if "O" in flags:
            data.append((value, value + size))
            rank = (0, 0, name)
        elif "F" in flags or flags[0] == "g" or flags[1] == "w":
            rank = ("F" not in flags, flags[1] == "w", name)
        else:
            continue
        if value not in ranked or rank < ranked[value]:
            ranked[value] = rank
    starts = {value: rank[2] for value, rank in ranked.items()}
    by_addr = {i.addr: k for k, i in enumerate(img.insns)}
    for k, insn in enumerate(img.insns):
        if insn.op in ("call", "rcall"):
            t = insn.target()
            nxt = img.insns[k + 1].addr if k + 1 < len(img.insns) else None
            if t is not None and t != nxt and t in by_addr:
                starts.setdefault(t, f"sub_{t:x}")
    order = sorted(starts)
    funcs = []
    for n, start in enumerate(order):
        f = Function(starts[start], start)
        end = order[n + 1] if n + 1 < len(order) else None
        f.insns = [i for i in img.insns if i.addr >= start and (end is None or i.addr < end)
                   and not any(lo <= i.addr < hi for lo, hi in data)
                   and (not code_secs or any(lo <= i.addr < hi for lo, hi in code_secs))]
        funcs.append(f)
    return funcs


def analyse(f: Function, img: Image, nxt_func: Function | None, fn_at) -> None:
    pushes = 0
    alloc = 0
    # Y (r29:r28) as an offset from SP when it was last read: an int, ABSOLUTE
    # when loaded with a constant (crt's stack set-up), None when unknown.
    y: int | str | None = None
    lo = f.start
    hi = nxt_func.start if nxt_func else 1 << 32
    for k, insn in enumerate(f.insns):
        op, ops = insn.op, insn.operands()
        dest = ops[0] if ops else ""
        if op == "push":
            pushes += 1
        elif op == "in" and dest in ("r28", "r29") and ops[1] in (_SP_LO, _SP_HI):
            y = 0
        elif op in ("sbiw", "adiw") and dest == "r28":
            if isinstance(y, int):
                n = int(ops[1], 0)
                y += -n if op == "sbiw" else n
        elif op in ("subi", "sbci") and dest in ("r28", "r29"):
            if isinstance(y, int):
                y -= int(ops[1], 0) << (8 if dest == "r29" else 0)
        elif op in ("sbc", "adc") and dest == "r29" and ops[1] == "r1":
            pass  # the carry of the subi/sbiw on r28 above it
        elif op == "ldi" and dest in ("r28", "r29"):
            y = _ABSOLUTE
        elif op == "out" and dest in (_SP_LO, _SP_HI):
            if ops[1] not in ("r28", "r29") or y is None:
                raise StackError(f"{f.name}: SP written at 0x{insn.addr:x} from a value this script cannot size")
            if isinstance(y, int) and (y & 0xFFFF) >= 0x8000:
                alloc = max(alloc, 0x10000 - (y & 0xFFFF))
        elif dest in ("r28", "r29") and op not in _NOT_DEST:
            y = None
        if op == "sei":
            f.sei = True
        elif op in ("call", "rcall"):
            t = insn.target()
            nxt = f.insns[k + 1].addr if k + 1 < len(f.insns) else None
            if t is None:
                raise StackError(f"{f.name}: cannot read the target of {op} at 0x{insn.addr:x}")
            if t == nxt or (op == "rcall" and ops and ops[0] == ".+0"):
                pushes += img.ret_bytes
            elif fn_at(t).name in _TABLEJUMP:
                f.tablejumps += 1
                f.indirect.append(insn)
            else:
                f.edges.append((t, img.ret_bytes, "call"))
        elif op in ("jmp", "rjmp") or (op.startswith("br") and op != "break"):
            t = insn.target()
            if t is None:
                raise StackError(f"{f.name}: cannot read the target of {op} at 0x{insn.addr:x}")
            if lo <= t < hi:
                continue
            if t == RESET_ADDRESS:
                continue
            if fn_at(t).name in _TABLEJUMP:
                f.tablejumps += 1
                f.indirect.append(insn)
            else:
                f.edges.append((t, 0, "jump"))
        elif op in ("icall", "eicall", "ijmp", "eijmp"):
            f.indirect.append(insn)
    if f.insns and nxt_func is not None and f.insns[-1].op not in ("ret", "reti", "jmp", "rjmp", "ijmp", "eijmp"):
        f.edges.append((nxt_func.start, 0, "falls into"))
    f.frame = pushes + alloc


def resolve_indirect(f: Function, funcs: list[Function], table, img: Image) -> None:
    if not f.indirect or f.name in _TABLEJUMP:
        return
    entry = table.get(base_name(f.name))
    sites = ", ".join(f"{i.op} at 0x{i.addr:x}" for i in f.indirect)
    if entry is None:
        raise StackError(f"{f.name}: indirect call with no entry in INDIRECT ({sites})")
    count, targets, _why = entry
    if count != len(f.indirect):
        raise StackError(f"{f.name}: INDIRECT lists {count} indirect site(s), the image has {len(f.indirect)} ({sites})")
    calls = any(i.op in ("icall", "eicall", "call", "rcall") for i in f.indirect)
    ret = img.ret_bytes if calls else 0
    starts = {g.start: g for g in funcs}
    for target in targets:
        if isinstance(target, Table):
            for addr in img.pointers(target):
                if addr not in starts:
                    raise StackError(f"{f.name}: {target[0]} points at 0x{addr:x}, which is no function's start")
                f.edges.append((addr, ret, "indirect"))
            continue
        if base_name(target) == base_name(f.name):
            continue
        hits = [g for g in funcs if base_name(g.name) == base_name(target)]
        if not hits:
            raise StackError(f"{f.name}: INDIRECT target {target} is not in the image")
        for g in hits:
            f.edges.append((g.start, ret, "indirect"))


def measure(text: str, table=None):
    table = INDIRECT if table is None else table
    img = Image(text)
    funcs = split_functions(img)
    starts = [f.start for f in funcs]

    def fn_at(addr: int) -> Function:
        lo, hi = 0, len(starts)
        while lo < hi:
            mid = (lo + hi) // 2
            if starts[mid] <= addr:
                lo = mid + 1
            else:
                hi = mid
        if lo == 0:
            raise StackError(f"no function at 0x{addr:x}")
        return funcs[lo - 1]

    for n, f in enumerate(funcs):
        analyse(f, img, funcs[n + 1] if n + 1 < len(funcs) else None, fn_at)

    vectors = fn_at(RESET_ADDRESS)
    targets = [i.target() for i in vectors.insns if i.op in ("jmp", "rjmp")]
    if not targets or targets[0] is None:
        raise StackError("cannot read the vector table at address 0")
    reset = fn_at(targets[0])
    handlers = []
    for t in targets[1:]:
        if t is not None and t != RESET_ADDRESS and fn_at(t) not in handlers:
            handlers.append(fn_at(t))

    memo: dict[int, tuple[int, list]] = {}
    active: list[Function] = []
    resolved: set[int] = set()

    def depth(f: Function) -> tuple[int, list]:
        if f.start in memo:
            return memo[f.start]
        if f in active:
            cycle = " -> ".join(g.name for g in active[active.index(f):] + [f])
            raise StackError(f"recursion: {cycle}")
        if f.start not in resolved:
            resolve_indirect(f, funcs, table, img)
            resolved.add(f.start)
        active.append(f)
        best, best_path = 0, []
        for t, ret, how in f.edges:
            g = fn_at(t)
            d, p = depth(g)
            if ret + d > best:
                best, best_path = ret + d, [(how, ret)] + p
            elif not best_path and ret + d == best:
                best_path = [(how, ret)] + p
        active.pop()
        memo[f.start] = (f.frame + best, [(f, f.frame)] + best_path)
        return memo[f.start]

    def reaches_sei(h: Function) -> bool:
        """Whether h, or any function it can reach, enables interrupts. Called
        after depth(h), which has resolved the indirect edges below h."""
        seen, todo = set(), [h]
        while todo:
            f = todo.pop()
            if f.start in seen:
                continue
            seen.add(f.start)
            if f.sei:
                return True
            todo += [fn_at(t) for t, _ret, _how in f.edges]
        return False

    main_d, main_p = depth(reset)
    isr = (0, [], None)
    for h in handlers:
        d, p = depth(h)
        if reaches_sei(h):
            raise StackError(f"{h.name}: an interrupt handler enables interrupts (sei); nesting is not counted")
        d += img.ret_bytes
        if d > isr[0]:
            isr = (d, p, h)
    stack = img.symbol("__stack")
    end = img.static_end(stack)
    if end > stack:
        raise StackError(f"static data ends at 0x{end:x}, above __stack 0x{stack:x}")
    return {
        "main": (main_d, main_p),
        "isr": isr,
        "stack_top": stack,
        "static_end": end,
        "available": stack - end + 1,
        "ret_bytes": img.ret_bytes,
    }


def render_path(path) -> list[str]:
    out = []
    pending = None
    for item in path:
        if isinstance(item[0], Function):
            f, frame = item
            via = f" ({pending[0]}, +{pending[1]} return address)" if pending and pending[1] else \
                  (f" ({pending[0]})" if pending else "")
            out.append(f"  {f.name:<40} {frame:5d}{via}")
        else:
            pending = item
    return out


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    ap.add_argument("elf", nargs="?")
    ap.add_argument("--dump", help="avr-objdump -f -h -t -d output, read in place of running the tool")
    ap.add_argument("--objdump", default="avr-objdump")
    ap.add_argument("--min-left", type=int, default=0, help="the fewest bytes the stack may have left")
    a = ap.parse_args(argv)
    if bool(a.elf) == bool(a.dump):
        ap.error("give an ELF or --dump, not both")
    name = a.elf or a.dump
    try:
        if a.dump:
            with open(a.dump, encoding="utf-8") as fh:
                text = fh.read()
        else:
            text = subprocess.run([a.objdump, "-f", "-h", "-t", "-d", a.elf], check=True,
                                  capture_output=True, text=True).stdout
        r = measure(text)
    except (StackError, OSError, subprocess.CalledProcessError) as e:
        print(f"stack-check: {name}: {e}", file=sys.stderr)
        return 1
    main_d, main_p = r["main"]
    isr_d, isr_p, isr_h = r["isr"]
    total = main_d + isr_d
    left = r["available"] - total
    print(f"stack-check: {name}: deepest path {main_d} bytes:")
    print("\n".join(render_path(main_p)))
    if isr_h is not None:
        print(f"  plus the deepest interrupt, {isr_h.name}, {isr_d} bytes with its return address:")
        print("\n".join(render_path(isr_p)))
    print(f"stack-check: stack 0x{r['stack_top']:x} down to static end 0x{r['static_end']:x}: "
          f"{r['available']} bytes, deepest {total}, left {left} (least allowed {a.min_left})")
    if left < a.min_left:
        print(f"STACK BUDGET EXCEEDED for {name}: {total} bytes needed, {r['available']} available", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
