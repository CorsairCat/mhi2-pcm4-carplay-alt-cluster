#!/usr/bin/env python3
"""A20 r5: A20 r3 with the first-session wireless drop fixed.

log_A20 session 1: once the Wi-Fi iAPChannel authenticated, the bridge
disconnected BT RFCOMM on purpose. The daemon took the RFCOMM loss as a reason
to reset the receiver and sent STOP for the live generation. The receiver
bridge deferred it while media was active, but the daemon's lease retried
every 100 ms for 2 s. One retry landed in the stream re-SETUP window, where
the hook's idle check (session pointer only) passed, so stopServer ran.
Video stopped and the phone tore down about 10 s later.

- wireless-daemon (cn-a20r5-live-wifi-stop.patch): RFCOMM loss with an
  authenticated Wi-Fi tunnel and live media only clears the RFCOMM
  identification. The worker's Reset also never STOPs a live tunnel session.
- libcarplay_hook.so: the idle check treats any connection with an
  encrypted pairing as busy, so a stray STOP cannot end a live session.

- libsi_adapter.so: when the receiver had already exited before SI began its
  wireless cleanup, our reset_jobs erased its stop notification and SI sat in
  state 18 until the 3 s release (log_A20). The cleanup hook now records that
  case and queues a tick, which releases state 18 at once.
- collect-evidence.sh: the unit has no od, so "HMI vehicle snapshot:" was
  empty in log_A20. It now reports size and magic instead.

Vehicle data stays on (r4 is not needed).
"""
import argparse
from pathlib import Path

from combine_cn import checked_card, write_card
from package import HERE, digest
from package_cn_a14 import HOOK, PREFIX
from package_cn_a15 import DAEMON, arm_elf
from package_cn_a17 import SI_ADAPTER
from package_cn_a20 import shell_gate
from package_cn_a20r2 import R3_MARKER
from refresh_qnx_shell import update_payload_manifest

FEATURE = "cn-a20r5-live-wifi-stop"


def package(source, output, hook, daemon, si_adapter):
    files = checked_card(source)
    if R3_MARKER not in files[PREFIX + "promotion-check.sh"][0]:
        raise ValueError("Expected the CN A20 r3 card as the source.")
    if PREFIX + FEATURE in files or PREFIX + "cn-a20r4-no-wireless-vehicle" in files:
        raise ValueError("Expected r3, not r4 or r5.")
    new = {
        HOOK: arm_elf(hook.read_bytes(), "libcarplay_hook.so", (
            b"SI-bound wireless transport installed", b"vehicle snapshot file feeding",
            b"$PAGCD,", b"/tmp/pcm4-vdata.bin", b"HIDSingleTouchScreenFillReport",
            b"two-finger touch started",
        ), absent=(b"libcarplay_apac.so",)),
        DAEMON: arm_elf(daemon.read_bytes(), "wireless-daemon", (
            b"graft connect-ready: car-initiated reconnect available", b"CP_LOCATION_MOTION",
            b"RFCOMM gone with live Wi-Fi session; keeping receiver",
            b"RFCOMM reset kept live Wi-Fi receiver (no STOP)",
        )),
        SI_ADAPTER: arm_elf(si_adapter.read_bytes(), "libsi_adapter.so", (
            b"[si-settle] device=", b"state 18 released: receiver gone", b"HMI refusal recorded",
            b"receiver exited before SI cleanup began; releasing state 18 now",
        )),
    }
    for name, data in new.items():
        if data == files[name][0]:
            raise ValueError(f"{name}: identical to the r3 build.")
        files[name] = (data, files[name][1])
    evidence = (HERE / "collect-evidence.sh").read_bytes()
    if b"magic PVD2" not in evidence or b"receiver exited before SI cleanup began" not in evidence:
        raise ValueError("collect-evidence.sh: the r5 snapshot or early-release report is missing.")
    shell_gate("collect-evidence.sh", evidence)
    files[PREFIX + "collect-evidence.sh"] = (evidence, files[PREFIX + "collect-evidence.sh"][1])
    files[PREFIX + FEATURE] = (b"RFCOMM handover never stops a live Wi-Fi receiver\n", 0o100644 << 16)
    update_payload_manifest(files, (FEATURE, "libcarplay_hook.so", "wireless-daemon", "collect-evidence.sh"))
    readme, rmode = files["README.md"]
    files["README.md"] = (readme + b"""

## CN A20 r5

Fixes the first wireless session after a restart dropping about 15 s in and
reconnecting. When the car hands the phone over from Bluetooth to Wi-Fi, it no
longer stops the CarPlay receiver, and if a receiver ever ends before the car
starts cleaning up, the car frees CarPlay at once instead of 3 s later. Install still waits and shows its result
(r3). Collect Wireless Evidence after a few restarts.
""", rmode)
    write_card(files, output)
    print("libcarplay_hook.so", digest(files[HOOK][0]))
    print("wireless-daemon", digest(files[DAEMON][0]))
    print("wireless/libsi_adapter.so", digest(files[SI_ADAPTER][0]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--hook", type=Path, required=True)
    parser.add_argument("--daemon", type=Path, required=True)
    parser.add_argument("--si-adapter", type=Path, required=True)
    args = parser.parse_args()
    package(args.source, args.output, args.hook, args.daemon, args.si_adapter)
