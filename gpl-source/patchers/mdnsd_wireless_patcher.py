#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""pcm4ac 0.8.4-rc1: a second mDNS responder for wireless CarPlay only.

The stock responder (/mnt/app/armle/usr/sbin/mdnsd, Apple mDNSResponder,
POSIX build) hard-codes its client socket and pid file under /var/run/mdnsd.
The stock wired dio_manager starts its own mdnsd at every wired session and
stops it at the end; SI's CarPlay cleanup then slays every process named
mdnsd. A wireless responder sharing those paths lost its socket at each wired
session. This patcher makes a copy that cannot collide with the stock one:

1. Paths: /var/run/mdnsd/... -> /var/run/mdnsw/... (one byte in each of the
   four strings: socket, pid file and their unused _ent pair). Every use of
   them is in udsserver_init/udsserver_exit (checked by disassembly).
2. Interfaces: SetupOneInterface() reads getenv("MDNS_DIRECTLINK_IFACE"),
   compares it with the interface name and stores the result as the
   direct-link flag. The env string (one reference) becomes "uap0", the getenv
   call a no-op, and the compare's result now rejects every interface not
   named uap0 through the stock error path (FreePosixNetworkInterface, never
   registered). The direct-link flag stays 0, as with the variable unset.
   Interfaces are listed again by the stock routing-socket refresh, so a
   hotspot that comes up later is picked up.

The copy is installed as pcm4ac-mdnsd, a name SI's "slay -m name mdnsd" does
not match (slay compares the full basename).

Usage: mdnsd_wireless_patcher.py STOCK_MDNSD OUTPUT
The output is only written when the input is the known build and every
patched location still holds the expected stock bytes.
"""
import hashlib
import struct
import sys

KNOWN = {
    "843581c874bf075854cb584e827117f609e8dc697ff22509d296444a413273f2": "stock mdnsd (all profiles)",
}
BASE = 0x100000  # first LOAD segment: file offset 0 maps to this address

IFACE = b"uap0\0"
PATHS = {  # address: stock string (the byte after "/var/run/mdns" becomes "w")
    0x163968: b"/var/run/mdnsd/mdnsd_ent\0",
    0x163984: b"/var/run/mdnsd/mdnsd\0",
    0x16399C: b"/var/run/mdnsd/mdnsd.pid\0",
    0x1639B8: b"/var/run/mdnsd/mdnsd_ent.pid\0",
}
ENV_NAME = 0x15BF74  # "MDNS_DIRECTLINK_IFACE", loaded only at 0x133ccc/0x133cd0
ENV_STOCK = b"MDNS_DIRECTLINK_IFACE\0"

NOP = 0xE320F000
CMP_R0_0 = 0xE3500000
MOVNE_R4_1 = 0x13A04001
WORDS = {  # address: (stock, patched)
    0x133CD4: (0xEBFF362A, NOP),         # bl getenv -> r0 stays &"uap0"
    0x133CE8: (0xE2700001, CMP_R0_0),    # rsbs r0, r0, #1 -> cmp r0, #0 (strcmp result)
    0x133CEC: (0x33A00000, MOVNE_R4_1),  # movcc r0, #0 -> movne r4, #1 (other name: error)
    0x133CF0: (0xE3013598, NOP),         # movw r3, #0x1598
    0x133CF4: (0xE7C50003, NOP),         # strb r0, [r5, r3] (direct-link flag stays 0)
}
# Context the patch relies on, left unchanged.
CONTEXT = {
    0x133CCC: 0xE30B0F74,  # movw r0, #0xbf74
    0x133CD0: 0xE3400015,  # movt r0, #0x15
    0x133CD8: 0xE2501000,  # subs r1, r0, #0
    0x133CDC: 0x0A000005,  # beq 0x133cf8 (not taken: r0 is the string)
    0x133CE0: 0xE1A00008,  # mov r0, r8 (interface name)
    0x133CE4: 0xEBFF3704,  # bl strcmp
    0x133CF8: 0xE3540000,  # cmp r4, #0
    0x133CFC: 0x1A000015,  # bne 0x133d58 -> FreePosixNetworkInterface
}


def word(data, at):
    return struct.unpack_from("<I", data, at - BASE)[0]


def patch(data):
    digest = hashlib.sha256(data).hexdigest()
    if digest not in KNOWN:
        raise SystemExit(f"unknown mdnsd build {digest[:12]}; not patched")
    for at, (stock, _) in WORDS.items():
        if word(data, at) != stock:
            raise SystemExit(f"unexpected bytes at {at:#x}; not patched")
    for at, stock in CONTEXT.items():
        if word(data, at) != stock:
            raise SystemExit(f"unexpected context at {at:#x}; not patched")
    for at, s in list(PATHS.items()) + [(ENV_NAME, ENV_STOCK)]:
        if data[at - BASE : at - BASE + len(s)] != s:
            raise SystemExit(f"unexpected string at {at:#x}; not patched")
    out = bytearray(data)
    for at, s in PATHS.items():
        new = s.replace(b"/var/run/mdnsd/", b"/var/run/mdnsw/", 1)
        assert len(new) == len(s)
        out[at - BASE : at - BASE + len(s)] = new
    out[ENV_NAME - BASE : ENV_NAME - BASE + len(ENV_STOCK)] = IFACE + b"\0" * (len(ENV_STOCK) - len(IFACE))
    for at, (_, new) in WORDS.items():
        struct.pack_into("<I", out, at - BASE, new)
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
