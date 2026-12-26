#!/usr/bin/env python3
"""Run the 0.7.16 iAP1 trigger hook of patched PCM4 SI images in Unicorn.

    test_si_iap1_trampoline.py NAME=PATCHED_SI [NAME=PATCHED_SI ...]

Starts at the hooked function entry (found from the cave: the trampoline that
loads adapter slot +32) and follows the code until it either returns to the
caller or reaches the fourth stock instruction. Cases:
  no adapter (root word 0), an adapter with the older 32-byte table (the word
  behind it is a live pointer that must never be called), an empty slot, a
  callback answering 0: the stock function runs with every register intact;
  a callback answering 1: the function returns 0 to its caller, stack intact.
Needs the unicorn Python package. No firmware file is written anywhere.
"""
import random
import struct
import sys

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC

REGS = [UC_ARM_REG_R0 + i for i in range(13)] + [UC_ARM_REG_SP, UC_ARM_REG_LR]
HEAP, STACK, CALLBACK, TRAP, RETURN = 0x300000, 0x410000, 0x500000, 0x500800, 0x500100
SLOT = 32
PROLOGUE = bytes.fromhex("f04f2de91cd04de20190a0e1")  # push {r4-r11,lr}; sub sp,#28; mov r9,r1


def page(value, up=False):
    return (value + 0xFFF) & ~0xFFF if up else value & ~0xFFF


def load(path):
    image = open(path, "rb").read()
    phoff, = struct.unpack_from("<I", image, 28)
    phnum, = struct.unpack_from("<H", image, 44)
    loads = [p for p in (struct.unpack_from("<8I", image, phoff + 32 * i) for i in range(phnum)) if p[0] == 1]
    cave = [p for p in loads if p[4] == 0x1000 and image[p[1]:p[1] + 4] == b"SIHX"]
    assert len(cave) == 1, "one SIHX cave"
    cave_va, cave_off = cave[0][2], cave[0][1]
    words = struct.unpack_from("<1024I", image, cave_off)
    assert words[4] == cave_va
    root_va = words[5]
    hits = [i for i in range(64, 1024) if words[i] == (0xE59CC000 | SLOT)]
    assert len(hits) == 1, "one trampoline loads slot +32"
    start = hits[0]
    while words[start] != 0xE92D500F:
        start -= 1
    hook_va = cave_va + 4 * start
    # The entry is the one place whose three first words branch to the trampoline.
    rx = [p for p in loads if p[2] == 0x100000][0]
    entries = []
    for off in range(rx[1], rx[1] + rx[4] - 12, 4):
        w = struct.unpack_from("<3I", image, off)
        if w[0] >> 24 == 0xEA and w[0] == w[1] == w[2]:
            va = rx[2] + off - rx[1]
            if (va + 8 + ((((w[0] & 0xFFFFFF) ^ 0x800000) - 0x800000) << 2)) & 0xFFFFFFFF == hook_va:
                entries.append(va)
    assert len(entries) == 1, "one hooked entry"
    return image, loads, root_va, hook_va, entries[0]


def run(name, path, rng):
    image, loads, root_va, hook_va, entry = load(path)
    total = 0
    for mode in ("no_root", "short_table", "no_slot", "stock", "held"):
        for _ in range(16):
            uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
            lo = min(page(p[2]) for p in loads)
            hi = max(page(p[2] + p[5], True) for p in loads)
            uc.mem_map(lo, hi - lo)
            for p in loads:
                uc.mem_write(p[2], image[p[1]:p[1] + p[4]])
            uc.mem_map(HEAP, 0x10000)
            uc.mem_map(STACK - 0x10000, 0x10000)
            uc.mem_map(CALLBACK, 0x1000)
            initial = [rng.getrandbits(32) for _ in REGS]
            initial[13], initial[14] = STACK - 0x100, RETURN
            for reg, value in zip(REGS, initial):
                uc.reg_write(reg, value)
            table = HEAP + 0x100
            uc.mem_write(root_va, struct.pack("<I", 0 if mode == "no_root" else table))
            uc.mem_write(table, struct.pack("<3I", 0x78414953, 3, 32 if mode == "short_table" else 36))
            slot = {"short_table": TRAP, "stock": CALLBACK, "held": CALLBACK}.get(mode, 0)
            uc.mem_write(table + SLOT, struct.pack("<I", slot))
            # The callback clobbers every caller-saved register and returns its verdict.
            verdict = int(mode == "held")
            uc.mem_write(CALLBACK, struct.pack("<6I", 0xE3A00000 | verdict, 0xE3A010A1, 0xE3A020A2,
                                               0xE3A030A3, 0xE3A0C0AC, 0xE12FFF1E))
            calls = []
            terminal = RETURN if verdict else entry + 12

            def trace(machine, address, size, _):
                assert address != TRAP, (name, mode, "called the word behind a short table")
                if address == CALLBACK:
                    assert machine.reg_read(UC_ARM_REG_SP) % 8 == 0
                    calls.append(tuple(machine.reg_read(UC_ARM_REG_R0 + i) for i in range(4)))
                if address == terminal:
                    machine.emu_stop()

            uc.hook_add(UC_HOOK_CODE, trace)
            uc.emu_start(entry, 0, count=200)
            assert uc.reg_read(UC_ARM_REG_PC) == terminal, (name, mode, "wrong exit")
            assert calls == ([tuple(initial[:4])] if slot == CALLBACK else []), (name, mode, calls)
            final = [uc.reg_read(reg) for reg in REGS]
            if verdict:
                # Returned to the caller with 0; callee-saved registers and the stack untouched.
                assert final[0] == 0 and final[4:12] == initial[4:12] and final[13] == initial[13], (name, mode)
            else:
                # The three displaced instructions ran, then the stock code continues.
                expect = list(initial)
                expect[9] = initial[1]
                expect[13] = initial[13] - 36 - 28
                assert final == expect, (name, mode, "registers")
                saved = struct.unpack("<9I", bytes(uc.mem_read(initial[13] - 36, 36)))
                assert list(saved) == initial[4:12] + [initial[14]], (name, mode, "saved registers")
            total += 1
    # The stock bytes under the hook are the ones the trampoline replays.
    words = image[next(p[1] + hook_va - p[2] for p in loads if p[2] <= hook_va < p[2] + p[4]):][:92]
    assert words[72:84] == PROLOGUE, (name, "displaced prologue")
    print("%s: entry %#x -> trampoline %#x, %d runs" % (name, entry, hook_va, total))
    return total


if __name__ == "__main__":
    rng = random.Random(716)
    total = sum(run(*item.split("=", 1), rng) for item in sys.argv[1:])
    print("si iap1 trampoline: %d runs passed on %d images" % (total, len(sys.argv) - 1))
