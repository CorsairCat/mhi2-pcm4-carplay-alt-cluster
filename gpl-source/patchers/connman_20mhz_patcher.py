#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""pcm4ac 0.8.5-rc6: run the car hotspot at 20 MHz on MU0815, MU0816 and MU0818.

The stock connectionmanager writes /tmp/uaputl.cfg from a built-in template
and loads it with `uaputl sys_config` at each hotspot start. On the three
older CN builds that template sets HTCapInfo=0x116e (40 MHz capable) and
writes the channel as `Channel=<n>,<mode>`, where the mode adds a secondary
channel: the hotspot runs 40 MHz wide with 20/40 coexistence off. Every
later build (MU1022, MU1101, MU1302, MU1394, MU1476, MU1502) uses
HTCapInfo=0x12c and `Channel=<n>`, i.e. 20 MHz.

Two same-length string edits give the older builds the later behaviour:

  " HTCapInfo=0x116e\\n"  ->  " HTCapInfo=0x012c\\n"   (the later builds' value)
  "Channel=%u,%s\\n TxPowerLevel="  ->  "Channel=%u\\n#%s\\nTxPowerLevel="
      (the mode moves to a comment line; the next line loses its leading
      blank, which uaputl skips anyway)

uaputl's config_get_line() skips leading blanks and every line whose first
non-blank character is '#' (checked in the stock 5eac78c3 build these
firmwares ship), so the channel is set with mode 0, no secondary channel.
No code changes.

Usage: connman_20mhz_patcher.py STOCK_CONNECTIONMANAGER OUTPUT
The output is only written when the input is a known build and each string
occurs exactly once.
"""
import hashlib
import sys

KNOWN = {
    "040b5370478a5b41fe7ecffc45788e4f36b530f1293824e9e3f537e5d7516c65": "MU0815",
    "5995c1bb4e25510a3b7b5c555dad6fe0fdcc8cef9d14abe0565039583a3b89cd": "MU0816",
    "1a0d8fcfe43a06d874ef4dbe9761786441d54534d87cd658f862026b128c79ff": "MU0818",
}
EDITS = (
    (b" HTCapInfo=0x116e\n", b" HTCapInfo=0x012c\n"),
    (b"Channel=%u,%s\n TxPowerLevel=", b"Channel=%u\n#%s\nTxPowerLevel="),
)


def patch(data: bytes) -> bytes:
    digest = hashlib.sha256(data).hexdigest()
    if digest not in KNOWN:
        raise ValueError(f"not a known 40 MHz connectionmanager build: {digest}")
    for old, new in EDITS:
        assert len(old) == len(new)
        if data.count(old) != 1:
            raise ValueError(f"{old!r} occurs {data.count(old)} times")
        data = data.replace(old, new)
    return data


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__.strip().splitlines()[-3], file=sys.stderr)
        return 2
    src = open(sys.argv[1], "rb").read()
    out = patch(src)
    with open(sys.argv[2], "wb") as f:
        f.write(out)
    print(f"{KNOWN[hashlib.sha256(src).hexdigest()]} {hashlib.sha256(src).hexdigest()} -> {hashlib.sha256(out).hexdigest()}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
