#!/usr/bin/env python3
"""0.7.7 Cayenne 958 HD: patch the shipped hook and renderers in place.

With the Cayenne 958 cluster profile selected, the phone is asked for a
480x512 cluster stream (safe area 112,50 256x412: the 0.6.12 240x256 area
doubled) and the renderer decodes 480x512 and draws it into the unchanged
0,0,240x256 window. The NVIDIA video mixer scales by exactly 1/2 in both
directions. Standard 448x448 is untouched: every patched instruction sits
inside the code that runs only for the Cayenne profile.

The binaries are the shipped builds (hook 0.6.11 db4950ba, renderers 0.6.9
CN eb1f1e6a / EU 1d347b17 / US c8e71b7b); each patch site is checked word for
word before it is written, and the result is pinned by its sha256.

usage: patch_cayenne_hd.py hook|runtime INPUT OUTPUT
"""
import hashlib
import struct
import sys

# (file offset, original word, patched word). ARM mov rd,#imm encodings as
# GCC 8.5 emits them (480 = 0x1e ror 28), so native/build-shipped.sh rebuilds
# the patched renderers byte for byte from the repository source.
HOOK = {
    "inputs": {"db4950baf73b12ee35f75d3483a370344033c606a6c2e4bef616742372b2b503"},
    "sites": [
        # safe_area(): if(cayenne){view_w,view_h, safe x,y,w,h}
        (0x55B0, 0xE3A030F0, 0xE3A03F78),  # view width 240 -> 480
        (0x55B8, 0xE3A03C01, 0xE3A03C02),  # view height 256 -> 512
        (0x55C0, 0xE3A03038, 0xE3A03070),  # safe x 56 -> 112
        (0x55C8, 0xE3A03019, 0xE3A03032),  # safe y 25 -> 50
        (0x55D0, 0xE3A03080, 0xE3A03C01),  # safe w 128 -> 256
        (0x55D8, 0xE3A030CE, 0xE3A03F67),  # safe h 206 -> 412
        # info_hook(): if(cayenne){adv_w,adv_h}
        (0x5AA8, 0xE3A030F0, 0xE3A03F78),  # advertised width 240 -> 480
        (0x5AB0, 0xE3A03C01, 0xE3A03C02),  # advertised height 256 -> 512
    ],
}
RUNTIME = {
    "inputs": {
        "eb1f1e6a002cb587e3c295e3dab6fd79cbd0e5b2f35020f1de2bb4dc07d83301",  # CN (mu0815, mu0816; mu0818 takes the CN output with its NvSS hash)
        "1d347b1711d72032485edc6ec60377541d829c20715d10e1d414b3b6427d13da",  # EU (mu1101, mu1394)
        "c8e71b7bd380e687c778761535f3d4de222b6e16a9b17a22a84df4d068990db2",  # US (mu1476, mu1502)
    },
    "sites": [
        # cluster_config(): if(profile==CAYENNE){video w,h; destination w,h}
        (0x5EA4, 0xE3A020F0, 0xE3A02F78),  # decode width 240 -> 480
        (0x5EB0, 0xE3A02C01, 0xE3A02C02),  # decode height 256 -> 512
        # 0x5EBC / 0x5EC8: destination 240x256, kept.
    ],
}
KEEP = {"runtime": [(0x5EBC, 0xE3A020F0), (0x5EC8, 0xE3A02C01)], "hook": []}


def patch(kind, data):
    spec = {"hook": HOOK, "runtime": RUNTIME}[kind]
    if hashlib.sha256(data).hexdigest() not in spec["inputs"]:
        raise SystemExit(f"{kind}: input is not a known shipped build")
    out = bytearray(data)
    for at, old, new in spec["sites"]:
        (word,) = struct.unpack_from("<I", out, at)
        if word != old:
            raise SystemExit(f"{kind}: 0x{at:x} is 0x{word:08x}, expected 0x{old:08x}")
        struct.pack_into("<I", out, at, new)
    for at, old in KEEP[kind]:
        if struct.unpack_from("<I", out, at)[0] != old:
            raise SystemExit(f"{kind}: kept word at 0x{at:x} changed")
    changed = sum(1 for a, b in zip(data, out) if a != b)
    if len(out) != len(data) or changed > 4 * len(spec["sites"]):
        raise SystemExit(f"{kind}: unexpected change size")
    return bytes(out)


def main(argv):
    if len(argv) != 4 or argv[1] not in ("hook", "runtime"):
        raise SystemExit(__doc__)
    with open(argv[2], "rb") as f:
        data = f.read()
    out = patch(argv[1], data)
    with open(argv[3], "wb") as f:
        f.write(out)
    print(f"{argv[1]} {hashlib.sha256(data).hexdigest()[:12]} -> {hashlib.sha256(out).hexdigest()}")


if __name__ == "__main__":
    main(sys.argv)
