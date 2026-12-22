#!/usr/bin/env python3
"""A20 r6: A20 r5 plus the fixes found in log_A20r5.

- HMI add-on, Busy.deviceNotDiscovered: after a drop SI reports the device
  list with the phone and, 30-50 ms later, without it. Auto-activation ran in
  the gap; Connecting deferred the "gone" message and it was replayed against
  the reconnected session, so the HMI tore its side down and the main display
  stayed off CarPlay while the cluster stream ran. The message is dropped
  while SI reports the wireless session CONNECTED/STARTED.
- HMI add-on, forget: a phone that leaves the PCM's Bluetooth device list
  (10 s after Bluetooth is ON) is written to /tmp/carplay_bt_forget; the
  daemon forgets it through the existing SI path, so it is no longer "known"
  and the CarPlay question returns for it.
- HMI add-on, vehicle values: "not reverse" is no longer sent as Drive, and a
  0 km range is no longer sent as a valid range.
- wireless-daemon: every log line carries the uptime; uap0 station count,
  signal and power state are logged on change (no addresses).
- Evidence: Bluetooth state, per-phone profile masks ("phone #n") and the
  reconnect indicator, marked when a wireless session is live; longer tails.

The Bluetooth profile guard is not active in r6; r6 records whether the stock
profiles come back during a session.
"""
import argparse
import json
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile

from combine_cn import checked_card, write_card
from package import HERE, digest
from package_cn_a12 import RECORD, STATE, replace_callback
from package_cn_a14 import PREFIX
from package_cn_a15 import DAEMON, arm_elf
from package_cn_a17 import SI_ADAPTER
from package_cn_a18 import SERVICE_MANAGER, VEHICLE
from package_cn_a20 import BTDSI, BTPROBE, check_jar as check_a20_jar, shell_gate
from package_cn_a20r5 import FEATURE as R5_FEATURE
from refresh_qnx_shell import update_payload_manifest

FEATURE = "cn-a20r6-stale-gone-forget"
BUSY = STATE + "DiscoveredState$Busy.class"
FIX = "local/pcm4/CnWirelessFix.class"


def check_jar(jar):
    check_a20_jar(jar)
    with ZipFile(BytesIO(jar.read_bytes())) as built:
        checks = {
            BUSY: (b"staleGone", b"local/pcm4/CnWirelessFix"),
            FIX: (b"stale device-gone dropped in ",),
            BTDSI: (b"reconnectIndicator", b"btState"),
            BTPROBE: (b"/tmp/carplay_bt_forget", b"phone deleted from the PCM list", b" profiles 0x"),
        }
        for name, markers in checks.items():
            data = built.read(name)
            for marker in markers:
                if marker not in data:
                    raise ValueError(f"{jar}: {name} lacks {marker.decode()!r}.")
        if built.read(BUSY)[7] != 48:
            raise ValueError(f"{jar}: {BUSY} is not Java 1.4.")


def package(source, output, daemon, stage6, stage7):
    files = checked_card(source)
    if PREFIX + R5_FEATURE not in files or PREFIX + FEATURE in files:
        raise ValueError("Expected the CN A20 r5 card as the source.")
    if b"receiver exited before SI cleanup began; releasing state 18 now" not in files[SI_ADAPTER][0]:
        raise ValueError("Expected the r5 card with the SI early release.")
    data = arm_elf(daemon.read_bytes(), "wireless-daemon", (
        b"graft connect-ready: car-initiated reconnect available", b"CP_LOCATION_MOTION",
        b"RFCOMM gone with live Wi-Fi session; keeping receiver",
        b"RFCOMM reset kept live Wi-Fi receiver (no STOP)",
        b"/tmp/carplay_bt_forget", b"phone deleted in the PCM device list", b"[wifi-sta] ", b"log-stamp",
    ))
    if data == files[DAEMON][0]:
        raise ValueError("wireless-daemon: identical to the r5 build.")
    files[DAEMON] = (data, files[DAEMON][1])

    evidence = (HERE / "collect-evidence.sh").read_bytes()
    for marker in (b"magic PVD2", b"carplay_bt_forget", b"[wifi-sta]", b"stale device-gone dropped",
                   b'tail -n 1500 "$prefix/tmp/pcm4-hook.log"'):
        if marker not in evidence:
            raise ValueError(f"collect-evidence.sh lacks {marker.decode()!r}.")
    shell_gate("collect-evidence.sh", evidence)
    files[PREFIX + "collect-evidence.sh"] = (evidence, files[PREFIX + "collect-evidence.sh"][1])

    record = json.loads(files[RECORD][0])
    for stage, jar in (("stage6", stage6), ("stage7", stage7)):
        check_jar(jar)
        jar_digest, manifest_digest = replace_callback(
            files, stage, jar, {SERVICE_MANAGER, BTDSI, BUSY}, VEHICLE | {BTPROBE, BTPROBE.replace(".class", "$Event.class")})
        record[f"{stage}_jar_sha256"] = jar_digest
        record[f"{stage}_manifest_sha256"] = manifest_digest
    files[RECORD] = ((json.dumps(record, indent=2) + "\n").encode(), files[RECORD][1])

    files[PREFIX + FEATURE] = (b"A20 r6: stale device-gone dropped, PCM delete forgets the phone, "
                               b"gear/range values, stamped daemon log, Bluetooth and Wi-Fi evidence\n",
                               0o100644 << 16)
    update_payload_manifest(files, (FEATURE, "wireless-daemon", "collect-evidence.sh"))
    readme, rmode = files["README.md"]
    files["README.md"] = (readme + b"""

## CN A20 r6

Install Wired CarPlay + Alt Screen once from this card (the HMI add-on
changed), restart, then Install Wireless CarPlay and restart again.

1. Main display: when wireless CarPlay reconnects after a drop, the PCM
   screen should switch to CarPlay again, not only the cluster.
2. Forget: deleting the phone in the PCM's Bluetooth device list also removes
   it as a known wireless CarPlay phone. The CarPlay question returns for it.
3. Car data: gear is reported only when the car gives it; a 0 km range is
   not sent.
4. Drops: this card does not change the session itself. Its evidence now has
   uptime on every daemon line, Wi-Fi station signal, and the phone's
   Bluetooth profile state during a session. Drive with it, then Collect
   Wireless Evidence after a drop, without restarting first.
""", rmode)
    write_card(files, output)
    print("wireless-daemon", digest(files[DAEMON][0]))
    for stage in ("stage6", "stage7"):
        print(stage, record[f"{stage}_jar_sha256"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--daemon", type=Path, required=True)
    parser.add_argument("--stage6", type=Path, required=True)
    parser.add_argument("--stage7", type=Path, required=True)
    args = parser.parse_args()
    package(args.source, args.output, args.daemon, args.stage6, args.stage7)
