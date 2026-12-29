#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
"""A stand-in for the Cortex-M probe tools, for scripts/test_cortex_m_flash.py.

Linked into a temporary directory under each tool's name (STM32_Programmer_CLI,
picotool, JLinkExe, pyocd, arm-none-eabi-objcopy) and put first on PATH. It
logs every call to $FAKE_LOG, one line each, and models the part's memory in
$FAKE_MEM: a write stores the file's bytes at its address, a read of the same
address and length gives them back, any other read gives 0xFF bytes,
FAKE_SHORT fewer than asked when that is set. A write erases what it covers:
every stored write that shares a byte with it is dropped first. A read at the
address FAKE_CORRUPT names gives its first byte inverted, a part that reads
back other than written. It talks to no device.

pyocd's register reads follow two switches. FAKE_AP1_LOCKED is a part whose
debug port is closed: a session that opens the core's port fails, and access
port 0 says that port is locked. FAKE_NOREAD=<how>:<address> spoils the read of
one address: `fail`, the tool exits 1; `silent`, it answers without the line;
`zero`, it reads 0, as a Non-secure read of a secured register may; `long`, the
value has a ninth digit.
"""

import json
import os
import sys


def load_mem():
    path = os.environ["FAKE_MEM"]
    if not os.path.exists(path):
        return {}
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def write(path, addr):
    mem = load_mem()
    with open(path, "rb") as f:
        data = f.read()
    lo, hi = int(addr, 0), int(addr, 0) + len(data)
    for key in [k for k, v in mem.items() if int(k) < hi and lo < int(k) + len(v) // 2]:
        del mem[key]
    mem[str(lo)] = data.hex()
    with open(os.environ["FAKE_MEM"], "w", encoding="utf-8") as f:
        json.dump(mem, f)


def read(addr, size, path):
    size = int(size, 0)
    data = bytes.fromhex(load_mem().get(str(int(addr, 0)), ""))
    if len(data) != size:
        data = b"\xff" * (size - int(os.environ.get("FAKE_SHORT", "0")))
    corrupt = os.environ.get("FAKE_CORRUPT")
    if data and corrupt and int(corrupt, 0) == int(addr, 0):
        data = bytes([data[0] ^ 0xFF]) + data[1:]
    with open(path, "wb") as f:
        f.write(data)


def after(argv, flag, n=1):
    i = argv.index(flag)
    return argv[i + 1:i + 1 + n]


DBGMCU_SR = 0xE00E40FC


def digits_at(addr):
    """The word at addr as pyocd's hex digits, None where it prints no line for it."""
    how, _, where = os.environ.get("FAKE_NOREAD", "").partition(":")
    how = how if where and int(where, 0) == addr else ""
    if how == "fail":
        sys.exit("pyocd (fake): memory transfer fault")
    if how in ("silent", "zero"):
        return None if how == "silent" else "00000000"
    if addr == DBGMCU_SR:
        word = 0x00010003 if os.environ.get("FAKE_AP1_LOCKED") else 0x00030003
    else:  # Little-endian in the memory model.
        word = int.from_bytes(bytes.fromhex(load_mem().get(str(addr), "ffffffff")), "little")
    return ("f" if how == "long" else "") + f"{word:08x}"


def pyocd_cmd(argv):
    commands = [argv[i + 1].split() for i, a in enumerate(argv[:-1]) if a == "-c"]
    no_init = "-N" in argv or "--no-init" in argv
    if os.environ.get("FAKE_AP1_LOCKED") and not no_init:
        sys.exit("pyocd (fake): the core's access port is locked")
    powered, tar = not no_init, None
    for name, *args in commands:
        if name == "initdp":
            powered = True
        elif name in ("writeap", "readap"):
            if not powered:
                sys.exit("pyocd (fake): the debug port is not powered up")
            if name == "writeap" and args[:2] == ["0", "0x04"]:
                tar = int(args[2], 0)
            elif name == "readap" and args == ["0", "0x0C"] and tar is not None:
                word = digits_at(tar)
                if word is not None:
                    print(f"AP register 0xc = 0x{word}")
        elif name == "read32":
            addr = int(args[0], 0)
            word = digits_at(addr)
            if word is not None:
                print(f"{addr:08x}:  {word}  |....|")
        elif name == "savemem":
            read(*args)


def main():
    tool = os.path.basename(sys.argv[0])
    argv = sys.argv[1:]
    with open(os.environ["FAKE_LOG"], "a", encoding="utf-8") as log:
        log.write(" ".join([tool] + argv) + "\n")
    if tool == "arm-none-eabi-objcopy":
        with open(argv[-2], "rb") as src, open(argv[-1], "wb") as dst:
            dst.write(src.read())
    elif tool == "STM32_Programmer_CLI":
        if "-u" in argv:
            read(*after(argv, "-u", 3))
        elif "-d" in argv:
            write(*after(argv, "-d", 2))
        elif "-ob" in argv:
            print("OPTION BYTES (fake)")
    elif tool == "picotool":
        if argv[0] == "save":
            lo, hi, path = after(argv, "-r", 3)
            read(lo, str(int(hi, 0) - int(lo, 0)), path)
        elif argv[0] == "load":
            write(after(argv, "-v")[0], after(argv, "-o")[0])
        elif argv[:2] == ["otp", "dump"]:
            print("OTP (fake)")
    elif tool == "JLinkExe":
        with open(after(argv, "-CommandFile")[0], encoding="utf-8") as f:
            for line in f:
                cmd, _, rest = line.strip().partition(" ")
                args = rest.split(",")
                # J-Link Commander reads an address without 0x as hex digits.
                addr = args[1] if len(args) > 1 else ""
                addr = addr if addr[:2].lower() == "0x" else "0x" + addr
                if cmd == "savebin":
                    read(addr, args[2], args[0])
                elif cmd == "loadbin":
                    write(args[0], addr)
    elif tool == "pyocd":
        if argv[0] == "cmd":
            pyocd_cmd(argv)
        elif argv[0] == "load":
            write(argv[-1], after(argv, "--base-address")[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())
