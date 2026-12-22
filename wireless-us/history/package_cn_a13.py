#!/usr/bin/env python3
"""Build the CN A13 AAC-fallback card from the A12 HMI-evidence card.

log_A12 showed the HMI fix working: CONNECTED, ActivatingSubsystem and a
queued StartService, after which DIO created the AirPlay server and
registered Bonjour. The receiver then stayed "not ready" until the daemon's
deadline. The wireless /info rewrite requires an AAC decoder, which it
builds from Cinemo (libNmeSDK). The CN K0816 / MU0815 firmware ships no
Cinemo library or plugins, so the first /info marked wireless unavailable
for the whole session.

A13 keeps everything from A12 and replaces:
- libcarplay_hook.so: without AAC, /info advertises voice (Opus) only and
  omits the wireless media stream (type 102) instead of failing. Every /info
  decision and a rejected audio SETUP are logged to the SI log as
  [dio-advert] lines (patch: cn-a13-aac-fallback.patch);
- cn-crash-evidence.sh: keeps the [dio-advert] lines and a redacted tail of
  /tmp/carplay_hook.log.
"""
import argparse
from pathlib import Path

from combine_cn import checked_card, write_card
from package import HERE, PROFILES, digest
from refresh_qnx_shell import update_payload_manifest

PREFIX = "pcm4-wireless/"
HOOK = PREFIX + "libcarplay_hook.so"


def package(source, output, hook):
    files = checked_card(source)
    factory, stock_dio, wired_dio, _ = PROFILES["cn-k0816-mu0815"]
    expected = {f"{checksum}  {name}" for name, checksum in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if set(files[PREFIX + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("Expected a CN K0816 / MU0815 SD card.")
    if PREFIX + "cn-hmi-evidence" not in files:
        raise ValueError("Expected the CN A12 HMI-evidence card as the source.")

    old = files[HOOK][0]
    new = hook.read_bytes()
    markers = (b"transport setup published", b"GPS layout guard:", b"bridge gen=%u phase=%s",
               b"SI-bound wireless transport installed")
    if (not new.startswith(b"\x7fELF\x01\x01") or new[18:20] != b"\x28\x00"
            or any(marker not in new for marker in markers)
            or b"AAC decoder unavailable; voice-only audio" not in new
            or b"SETUP audio stream rejected" not in new):
        raise ValueError("Expected the CN ARM A13 receiver hook.")
    if any(marker not in old for marker in markers) or b"[dio-advert]" in old:
        raise ValueError("The source card does not carry the A8-A12 receiver hook.")
    if len(new) != len(old):
        # The rebuild of the unchanged A8 source differs only in its build stamp;
        # the size changes only with the source patch.
        print(f"receiver hook size {len(old)} -> {len(new)}")
    files[HOOK] = (new, files[HOOK][1])

    evidence = (HERE / "cn-crash-evidence.sh").read_bytes()
    if b"carplay_hook.log" not in evidence or b"dio-advert" not in evidence:
        raise ValueError("cn-crash-evidence.sh lacks the receiver hook evidence.")
    files[PREFIX + "cn-crash-evidence.sh"] = (evidence, files[PREFIX + "cn-crash-evidence.sh"][1])
    feature = "cn-aac-fallback"
    files[PREFIX + feature] = (b"Voice-only wireless audio when the firmware has no AAC decoder; /info diagnostics.\n",
                               0o100644 << 16)
    update_payload_manifest(files, (feature,))

    readme, mode = files["README.md"]
    readme += b"""

## CN A13 AAC-fallback trial

A12 reached the AirPlay receiver for the first time, but the receiver then
disabled wireless because this firmware has no AAC audio decoder. A13 starts
the receiver without AAC: picture, touch, calls and Siri are expected to
work; music over wireless may be silent. Install and test exactly as for A12.
If CarPlay does not appear, wait at least 30 seconds, use Collect Wireless
Evidence, wait another 30 seconds and collect again, all before any reset.
"""
    files["README.md"] = (readme, mode)
    write_card(files, output)
    print("receiver hook", digest(new))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--hook", type=Path, required=True)
    args = parser.parse_args()
    package(args.source, args.output, args.hook)
