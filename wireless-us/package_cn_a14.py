#!/usr/bin/env python3
"""Build the CN A14 NvMedia-AAC card from the A13 AAC-fallback card.

A13 starts the receiver without AAC because the CN K0816 / MU0815 firmware has
no Cinemo. The firmware does carry an AAC-LC decoder: NVIDIA's
/mnt/app/root/lib-target/libnvmedia_audio.so, which the stock Android Auto
receiver (eso/bin/apps/gal) uses, and whose only extra dependency (libnvos.so)
dio_manager already maps. log_A12 also showed the HMI giving up on
ActivatingSubsystem after its stock 10 s wait.

A14 keeps everything from A13 and replaces:
- libcarplay_hook.so: when Cinemo is absent, wireless AAC-LC 44.1/48 kHz
  stereo is decoded through libnvmedia_audio.so (codec 4, raw AUs). Every
  decoder first decodes one silent AU; only then is AAC, and so the wireless
  media stream (type 102), advertised. Without it the A13 voice-only fallback
  remains. Logged to the SI log as [dio-aac] lines (patch:
  cn-a14-nvmedia-aac.patch);
- the CN callback add-ons: CnWirelessFix lengthens the ActivatingSubsystem
  timeout from 10 s to 30 s for WLAN CarPlay devices only;
- cn-crash-evidence.sh: keeps the [dio-aac] lines.
"""
import argparse
import json
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile

from combine_cn import checked_card, write_card
from package import HERE, PROFILES, digest
from package_cn_a12 import FIX, RECORD, STATE, replace_callback
from refresh_qnx_shell import update_payload_manifest

PREFIX = "pcm4-wireless/"
HOOK = PREFIX + "libcarplay_hook.so"
ACTIVATING = STATE + "DiscoveredState$Busy$SubsystemActive$ActivatingSubsystem.class"


def check_hook(old, new):
    markers = (b"transport setup published", b"GPS layout guard:", b"bridge gen=%u phase=%s",
               b"SI-bound wireless transport installed", b"AAC decoder unavailable; voice-only audio",
               b"SETUP audio stream rejected")
    if (not new.startswith(b"\x7fELF\x01\x01") or new[18:20] != b"\x28\x00"
            or any(marker not in new for marker in markers)
            or b"/mnt/app/root/lib-target/libnvmedia_audio.so" not in new
            or b"NvMediaAudioDecoderDecode" not in new
            or b"nvmedia AAC-LC ready" not in new):
        raise ValueError("Expected the CN ARM A14 receiver hook.")
    if any(marker not in old for marker in markers) or b"libnvmedia_audio" in old:
        raise ValueError("The source card does not carry the A13 receiver hook.")


def check_jar(jar):
    with ZipFile(BytesIO(jar.read_bytes())) as built:
        if b"activationTimeout" not in built.read(ACTIVATING):
            raise ValueError(f"{jar} lacks the ActivatingSubsystem timeout hook.")
        fix = built.read(FIX)
        if b"activation timeout " not in fix or b"activationTimeout" not in fix:
            raise ValueError(f"{jar} lacks CnWirelessFix.activationTimeout.")


def package(source, output, hook, stage6, stage7):
    files = checked_card(source)
    factory, stock_dio, wired_dio, _ = PROFILES["cn-k0816-mu0815"]
    expected = {f"{checksum}  {name}" for name, checksum in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if set(files[PREFIX + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("Expected a CN K0816 / MU0815 SD card.")
    for feature in ("cn-hmi-evidence", "cn-aac-fallback"):
        if PREFIX + feature not in files:
            raise ValueError("Expected the CN A13 AAC-fallback card as the source.")

    new = hook.read_bytes()
    check_hook(files[HOOK][0], new)
    files[HOOK] = (new, files[HOOK][1])

    evidence = (HERE / "cn-crash-evidence.sh").read_bytes()
    if b"dio-aac" not in evidence or b"carplay_hook.log" not in evidence:
        raise ValueError("cn-crash-evidence.sh lacks the [dio-aac] evidence.")
    files[PREFIX + "cn-crash-evidence.sh"] = (evidence, files[PREFIX + "cn-crash-evidence.sh"][1])

    record = json.loads(files[RECORD][0])
    for stage, jar in (("stage6", stage6), ("stage7", stage7)):
        check_jar(jar)
        jar_digest, manifest_digest = replace_callback(files, stage, jar)
        record[f"{stage}_jar_sha256"] = jar_digest
        record[f"{stage}_manifest_sha256"] = manifest_digest
    files[RECORD] = ((json.dumps(record, indent=2) + "\n").encode(), files[RECORD][1])

    feature = "cn-nvmedia-aac"
    files[PREFIX + feature] = (b"Wireless AAC media via libnvmedia_audio.so; 30 s HMI activation wait.\n",
                               0o100644 << 16)
    update_payload_manifest(files, (feature,))

    readme, mode = files["README.md"]
    readme += b"""

## CN A14 NvMedia-AAC trial

A14 decodes wireless music with the PCM's own AAC decoder (the one Android
Auto uses), so the receiver can advertise full audio again, and gives the
wireless phone 30 seconds instead of 10 to start before the PCM gives up.
Install Wired CarPlay + Alt Screen once from this card (the HMI add-on
changed), restart, check that wired CarPlay still works, then run Test
Wireless CarPlay and restart again. If CarPlay does not appear, wait at least
30 seconds, use Collect Wireless Evidence, wait another 30 seconds and collect
again, all before any reset. If it appears, also play music and make a call.
"""
    files["README.md"] = (readme, mode)
    write_card(files, output)
    print("receiver hook", digest(new))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--hook", type=Path, required=True)
    parser.add_argument("--stage6-callback", type=Path, required=True)
    parser.add_argument("--stage7-callback", type=Path, required=True)
    args = parser.parse_args()
    package(args.source, args.output, args.hook, args.stage6_callback, args.stage7_callback)
