#!/usr/bin/env python3
"""Rebuild the CN A20 card as A20 r2/r3: only the PF readback / Install fixes.

On the car A20 Install stopped at "Reading PF anchor rules." After its 5 s
timeout promotion-check.sh killed pfctl and then waited for it without a
limit; a pfctl blocked in a /dev/pf ioctl does not die at once, so Install
could hang there for good. r2 waits at most 3 s after the kill, then leaves
the reader behind and fails the readback as a timeout. The card carries the
script twice: promotion-check.sh (GEM Install) and saved-readback.sh (the
installed runtime copy).

r3 (built from r2 with --r3): r2 still stopped, now at "Reading PF root
rules.", with no timeout line, so the Install job itself stops. The readback
prints "Still waiting for pfctl (...)" each second and, on a timeout, pfctl's
thread state (pidin -P pfctl, no arguments). entry.sh starts the Install job
with HUP and TERM ignored (so GEM ending its process group cannot stop it) and
waits up to 3 minutes to show the result on the Install screen.
"""
import argparse
from pathlib import Path

from combine_cn import checked_card, write_card
from package import HERE, digest
from package_cn_a14 import PREFIX
from package_cn_a20 import FEATURE as A20_FEATURE, shell_gate
from refresh_qnx_shell import update_payload_manifest

MARKER = b"reader did not exit after KILL; left behind"
R3_MARKER = b"Still waiting for pfctl"
ENTRY_MARKER = b"(trap '' 1 15; run_action)"


def package(source, output, r3=False):
    files = checked_card(source)
    if PREFIX + A20_FEATURE not in files:
        raise ValueError("Expected the CN A20 card as the source.")
    data = (HERE / "promotion-check.sh").read_bytes()
    if MARKER not in data or (R3_MARKER in data) != r3:
        raise ValueError("promotion-check.sh does not match the requested revision.")
    shell_gate("promotion-check.sh", data)
    for name in ("promotion-check.sh", "saved-readback.sh"):
        old, mode = files[PREFIX + name]
        if old == data:
            raise ValueError(f"{name}: already this script.")
        if R3_MARKER in old or (MARKER in old) != r3:
            raise ValueError(f"{name}: unexpected source copy (r3 builds from r2).")
        files[PREFIX + name] = (data, mode)
    if r3:
        entry = (HERE / "entry.sh").read_bytes()
        if ENTRY_MARKER not in entry or ENTRY_MARKER in files[PREFIX + "entry.sh"][0]:
            raise ValueError("entry.sh: expected the r3 TERM shield over the r2 copy.")
        shell_gate("entry.sh", entry)
        files[PREFIX + "entry.sh"] = (entry, files[PREFIX + "entry.sh"][1])
    update_payload_manifest(files)
    readme, mode = files["README.md"]
    note = b"""

## CN A20 r3

Install now waits on its own screen (up to 3 minutes) and shows the result
there; Wireless Install status is only needed if it says STILL RUNNING. The
Install job ignores HUP and TERM, so leaving the screen does not stop it. The
log prints "Still waiting for pfctl (root, N s)." each second while the PF
rules are read, and pfctl's thread state on a timeout. If Install still stops with no further line, the job
was killed outright: send the wireless-install log and a Collect Wireless
Evidence bundle from the same boot.
""" if r3 else b"""

## CN A20 r2

Same as A20 except the PF readback used by Install and the wireless runtime:
a pfctl that does not answer can no longer hang Install at "Reading PF anchor
rules.". If Install still fails there, Wireless Install status shows "PF
anchor readback timed out"; send the wireless-install log from pcm4-tests/logs.
"""
    files["README.md"] = (readme + note, mode)
    write_card(files, output)
    print("promotion-check.sh / saved-readback.sh", digest(data))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--r3", action="store_true", help="build r3 from the r2 card")
    args = parser.parse_args()
    package(args.source, args.output, args.r3)
