#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""pcm4ac 0.8.0: mark every hotspot start and stop in a RAM file.

The stock connectionmanager starts and stops the car hotspot (Clamp S, boot
set-up) by running /mnt/app/armle/sbin/uaputl bss_start / bss_stop. Both go
through uaputl's send_bss_ctl_ioctl(), which prints "BSS started!" once the
driver reports the BSS running, and "BSS stopped!" once the stop succeeded.

This patcher replaces those two puts() calls with calls to a small routine
that prints the same line and then writes "started" or "stopped" to
MARKER_PATH (fopen64/fprintf/fclose, all already imported). If the file
cannot be opened the routine just returns; uaputl's result never changes.

The routine is placed over print_sys_cfg_cipher_usage() and the two strings
over is_tx_rate_valid(): neither is called or referenced anywhere in the
binary (checked by disassembly). Both known builds (5eac78c3: CN/JP MU0815,
MU0816, MU0818; e0bf1966: MU1022, MU1101, MU1394, MU1476, MU1502) have
identical code; they differ only outside the loaded segments.

Usage: uaputl_hotspot_patcher.py STOCK_UAPUTL OUTPUT
The output is only written when the input is a known build and every patched
location still holds the expected stock bytes.
"""
import hashlib
import struct
import sys

KNOWN = {
    "5eac78c3e12b87acc5e34f76d45a25b36291af1b8a04bcc1bd97a632ff20519d": "older CN build",
    "e0bf19668b3a300d2591462c94415fce9f7b82684d5fc8509d1ae4e380634d0e": "newer build",
}
BASE = 0x100000  # first LOAD segment: file offset 0 maps to this address

MARKER_PATH = b"/ramdisk/var/run/pcm4-wireless/hotspot\0"
MODE = b"w\0"

PUTS, FPRINTF, FCLOSE, FOPEN64 = 0x100E50, 0x100EC8, 0x100F64, 0x101000
STR_STARTED, STR_STOPPED = 0x122E98, 0x122EA0  # "started", "stopped" (BSS status names)
CALL_STARTED = 0x113D20  # bl puts("BSS started!")
CALL_STOPPED = 0x113DA4  # bl puts("BSS stopped!")
CAVE = 0x102278  # print_sys_cfg_cipher_usage, 116 bytes, unreferenced
CAVE_SIZE = 116
DATA = 0x102DE8  # is_tx_rate_valid, 108 bytes, unreferenced
DATA_SIZE = 108

# Stock bytes the patch expects (first words of each overwritten function).
EXPECT = {
    CALL_STARTED: 0xEBFFB44A,
    CALL_STOPPED: 0xEBFFB429,
    CAVE: 0xE92D4070,
    DATA: 0xE92D4010,
}
EXPECT_STRINGS = {STR_STARTED: b"started\0", STR_STOPPED: b"stopped\0"}


def bl(at, target, cond=0xE):
    off = (target - (at + 8)) >> 2
    return (cond << 28) | 0x0B000000 | (off & 0xFFFFFF)


def b(at, target, cond=0xE):
    off = (target - (at + 8)) >> 2
    return (cond << 28) | 0x0A000000 | (off & 0xFFFFFF)


def movw(rd, imm):
    imm &= 0xFFFF
    return 0xE3000000 | ((imm >> 12) << 16) | (rd << 12) | (imm & 0xFFF)


def movt(rd, imm):
    imm = (imm >> 16) & 0xFFFF
    return 0xE3400000 | ((imm >> 12) << 16) | (rd << 12) | (imm & 0xFFF)


PUSH_R4_R6_LR = 0xE92D4070  # push {r4, r5, r6, lr}
POP_R4_R6_PC = 0xE8BD8070  # pop {r4, r5, r6, pc}
SUBS_R4_R0_0 = 0xE2504000  # subs r4, r0, #0
MOV_R1_R5 = 0xE1A01005
MOV_R0_R4 = 0xE1A00004
EQ = 0x0


def cave_code():
    path = DATA
    mode = DATA + len(MARKER_PATH)
    started = CAVE
    stopped = CAVE + 0x14
    common = CAVE + 0x28
    done = common + 0x2C
    words = {}

    def put(at, w):
        words[at] = w

    # started: print the stock line, value "started"
    put(started + 0x00, PUSH_R4_R6_LR)
    put(started + 0x04, bl(started + 0x04, PUTS))
    put(started + 0x08, movw(5, STR_STARTED))
    put(started + 0x0C, movt(5, STR_STARTED))
    put(started + 0x10, b(started + 0x10, common))
    # stopped: print the stock line, value "stopped"
    put(stopped + 0x00, PUSH_R4_R6_LR)
    put(stopped + 0x04, bl(stopped + 0x04, PUTS))
    put(stopped + 0x08, movw(5, STR_STOPPED))
    put(stopped + 0x0C, movt(5, STR_STOPPED))
    put(stopped + 0x10, b(stopped + 0x10, common))
    # common: fp = fopen64(path, "w"); if (fp) { fprintf(fp, value); fclose(fp); }
    put(common + 0x00, movw(0, path))
    put(common + 0x04, movt(0, path))
    put(common + 0x08, movw(1, mode))
    put(common + 0x0C, movt(1, mode))
    put(common + 0x10, bl(common + 0x10, FOPEN64))
    put(common + 0x14, SUBS_R4_R0_0)
    put(common + 0x18, b(common + 0x18, done, EQ))
    put(common + 0x1C, MOV_R1_R5)
    put(common + 0x20, bl(common + 0x20, FPRINTF))
    put(common + 0x24, MOV_R0_R4)
    put(common + 0x28, bl(common + 0x28, FCLOSE))
    put(done, POP_R4_R6_PC)
    assert max(words) + 4 - CAVE <= CAVE_SIZE
    return words, started, stopped


def word(data, at):
    return struct.unpack_from("<I", data, at - BASE)[0]


def patch(data):
    digest = hashlib.sha256(data).hexdigest()
    if digest not in KNOWN:
        raise SystemExit(f"unknown uaputl build {digest[:12]}; not patched")
    for at, w in EXPECT.items():
        if word(data, at) != w:
            raise SystemExit(f"unexpected bytes at {at:#x}; not patched")
    for at, s in EXPECT_STRINGS.items():
        if data[at - BASE : at - BASE + len(s)] != s:
            raise SystemExit(f"unexpected string at {at:#x}; not patched")
    out = bytearray(data)
    words, started, stopped = cave_code()
    # fill both regions first so no stock instruction is left half-used
    out[CAVE - BASE : CAVE - BASE + CAVE_SIZE] = struct.pack("<I", 0xE7F000F0) * (CAVE_SIZE // 4)
    out[DATA - BASE : DATA - BASE + DATA_SIZE] = b"\0" * DATA_SIZE
    for at, w in words.items():
        struct.pack_into("<I", out, at - BASE, w)
    strings = MARKER_PATH + MODE
    assert len(strings) <= DATA_SIZE
    out[DATA - BASE : DATA - BASE + len(strings)] = strings
    struct.pack_into("<I", out, CALL_STARTED - BASE, bl(CALL_STARTED, started))
    struct.pack_into("<I", out, CALL_STOPPED - BASE, bl(CALL_STOPPED, stopped))
    return bytes(out), digest


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    data = open(sys.argv[1], "rb").read()
    out, digest = patch(data)
    with open(sys.argv[2], "xb") as f:
        f.write(out)
    print(f"{KNOWN[digest]} {digest[:12]} -> {hashlib.sha256(out).hexdigest()}")


if __name__ == "__main__":
    main()
