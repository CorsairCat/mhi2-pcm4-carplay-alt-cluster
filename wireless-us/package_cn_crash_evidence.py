#!/usr/bin/env python3
"""Add native crash evidence collection to the CN recovery trial."""
import argparse
from pathlib import Path

from combine_cn import checked_card, write_card
from package import HERE, PROFILES
from refresh_qnx_shell import update_payload_manifest


def package(source, output, receiver_hook=None, daemon=None, admission_fix=False):
    files = checked_card(source)
    prefix = "pcm4-wireless/"
    factory, stock_dio, wired_dio, _ = PROFILES["cn-k0816-mu0815"]
    expected = {f"{checksum}  {name}" for name, checksum in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if set(files[prefix + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("Expected a CN K0816 / MU0815 SD card.")
    for name in ("collect-evidence.sh", "cn-crash-evidence.sh"):
        files[prefix + name] = ((HERE / name).read_bytes(), 0o100755 << 16)
    restored_gps = False
    if admission_fix and (
        receiver_hook is None or daemon is None or prefix + "cn-native-pf-order" not in files
    ):
        raise ValueError("The admission fix requires both rebuilt binaries and the CN saved-PF trial.")
    if receiver_hook is not None and daemon is not None:
        for name, path, markers in (
            ("libcarplay_hook.so", receiver_hook, (
                b"transport setup published", b"CN wireless vehicle GPS forwarding",
            ) + ((b"GPS layout guard:", b"bridge gen=%u phase=%s") if admission_fix else ())),
            ("wireless-daemon", daemon, (
                b"receiver START deadline", b"receiver lost ownership before READY",
            ) + ((b"CP_CN_RECEIPT_PATH", b"ownership confirmation after bridge READY") if admission_fix else ())),
        ):
            data = path.read_bytes()
            if (not data.startswith(b"\x7fELF\x01\x01") or data[18:20] != b"\x28\x00"
                    or any(marker not in data for marker in markers)):
                raise ValueError(f"Expected the CN ARM timing-trial build for {name}.")
            files[prefix + name] = (data, files[prefix + name][1])
        restored_gps = b"CN vehicle GPS sample queued" in files[prefix + "libcarplay_hook.so"][0]
    new_names = ["cn-crash-evidence.sh"]
    if admission_fix:
        for shipped, source_name in (("manage.sh", "manage.sh"), ("runtime.sh", "cn-runtime.sh")):
            files[prefix + shipped] = ((HERE / source_name).read_bytes(), 0o100755 << 16)
        feature = "cn-media-receipt"
        files[prefix + feature] = (b"Require verified live wireless media for permanent install.\n", 0o100644 << 16)
        new_names.append(feature)
    update_payload_manifest(files, new_names)
    readme, mode = files["README.md"]
    if b"## Native crash evidence" not in readme:
        readme += b"""

## Native crash evidence

After reproducing the failure, use **Collect Wireless Evidence** before
resetting wireless or restarting PCM. Look under
`pcm4-tests/logs/wireless-evidence-*/native-crash/`.
The folder contains QNX crash log lines, live thread backtraces, and live
module maps. The PCM's existing dumper may also leave a postmortem core for
the matching process. The collector copies up to four eligible cores, at
most 8 MiB each. `cores.txt` records the result. A live snapshot can belong
to a replacement process, so use the PID in the fault line when comparing.
"""
    if admission_fix:
        readme += b"""

## CN receiver admission and reconnect trial

If an older trial is staged, use its matching card to Reset to Working Wired
CarPlay, then reboot PCM. Start Test Wireless CarPlay with this card and
reboot into the trial. Leave USB unplugged. Test a cold-boot connection and
one Bluetooth reconnect, then collect Wireless Evidence. Install Wireless
requires a live wireless CarPlay session. If the phone stays loading, collect
the evidence while PCM is still running before any reboot or reset.
"""
    elif receiver_hook is not None and daemon is not None:
        readme += b"""

## CN A7 timing trial

Wireless CarPlay waits for transport setup and confirms the same SI receiver
still owns the session after START.
Collect Wireless Evidence records receiver startup milestones with their PIDs.
"""
        if restored_gps:
            readme += b"""
PCM GPS forwarding uses the verified MU0815 NMEA byte layout. If the native
library layout check fails, wireless CarPlay skips PCM GPS forwarding.
"""
        else:
            readme += b"""
PCM vehicle GPS forwarding to wireless CarPlay is temporarily disabled
to bypass the crash found in the A7 cores.
"""
    files["README.md"] = (readme, mode)
    write_card(files, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--receiver-hook", type=Path)
    parser.add_argument("--daemon", type=Path)
    parser.add_argument("--admission-fix", action="store_true")
    args = parser.parse_args()
    if (args.receiver_hook is None) != (args.daemon is None):
        parser.error("--receiver-hook and --daemon are required together")
    package(args.source, args.output, args.receiver_hook, args.daemon, args.admission_fix)
