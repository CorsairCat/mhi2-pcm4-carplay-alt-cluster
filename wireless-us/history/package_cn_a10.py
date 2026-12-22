#!/usr/bin/env python3
"""Build the CN A10 HMI-settle card from the A9 drain-bound card.

A10 keeps the A9 receiver hook, admission and drain logic. It replaces:
- wireless/libsi_adapter.so: answers SI_BUSY to ACTIVATE until a wireless
  phone record has been published to the HMI for 3.5 s, so DSI CONNECTED
  reaches TMDeviceControl in ReadyForConnect instead of being dropped in
  NotDiscoveredState; logs [si-settle] and [si-publish];
- wireless-daemon: backs off CANCEL/REMOVE reissues (4 s up to 32 s) once
  the receiver has exited but native SI still owns the session;
- the CN callback add-ons: add the CnSmiProbe HMI evidence hooks;
- evidence shell scripts.
"""
import argparse
from io import BytesIO
import json
from pathlib import Path
from zipfile import ZipFile

from combine_cn import checked_card, write_card
from package import HERE, PROFILES, digest
from refresh_qnx_shell import update_payload_manifest

PREFIX = "pcm4-wireless/"
ADDON = "pcm4-cluster-addon.jar"
REGISTRY = "pcm4-tests/stage6/known-variants.manifest"
RECORD = "pcm4-tests/stage6/BUILD_RECORD.json"
TM = "de/audi/app/terminalmode/"
STATE = TM + "device/TMDeviceControl$SM$BaseState$"
SMI = {
    "local/pcm4/CnSmiProbe.class",
    TM + "dsi/smartphoneintegration/SmartphoneIntegrationDSILifecycleController$SmartphoneIntegrationDSIListener.class",
    TM + "device/TMDeviceControl.class",
    STATE + "NotDiscoveredState.class",
    STATE + "DiscoveredState.class",
    STATE + "DiscoveredState$ReadyForConnect.class",
    STATE + "DiscoveredState$Busy$SubsystemActive$ActivatingSubsystem.class",
    TM + "smartphone/carplay/CarPlayDSIManager.class",
}


def arm_elf(data, name, markers):
    if not data.startswith(b"\x7fELF\x01\x01") or data[18:20] != b"\x28\x00":
        raise ValueError(f"{name} is not a QNX ARM ELF.")
    missing = [marker for marker in markers if marker not in data]
    if missing:
        raise ValueError(f"{name} lacks the A10 build markers {missing}.")
    return data


def replace_callback(files, stage, jar):
    path = f"pcm4-tests/{stage}/full/"
    old, mode = files[path + ADDON]
    new = jar.read_bytes()
    with ZipFile(BytesIO(old)) as source, ZipFile(BytesIO(new)) as built:
        names, added = source.namelist(), set(built.namelist()) - set(source.namelist())
        if added != SMI or set(built.namelist()) != set(names) | SMI:
            raise ValueError(f"The {stage} add-on must be the A9 add-on plus the SMI hooks: {sorted(added ^ SMI)}")
        changed = [name for name in names if source.read(name) != built.read(name)]
        if changed:
            raise ValueError(f"The {stage} add-on changes A9 entries: {changed}")
        if b"smi probe class loaded" not in built.read("local/pcm4/CnSmiProbe.class"):
            raise ValueError(f"The {stage} SMI probe lacks the class-load evidence line.")
        for name in SMI - {"local/pcm4/CnSmiProbe.class"}:
            if b"local/pcm4/CnSmiProbe" not in built.read(name):
                raise ValueError(f"The {stage} hooked class {name} does not call the probe.")
    old_digest, new_digest = digest(old), digest(new)
    files[path + ADDON] = (new, mode)
    for name in ("manifest", "SHA256SUMS"):
        data, entry_mode = files[path + name]
        if data.count(old_digest.encode()) != 1:
            raise ValueError(f"The A9 {stage} add-on hash is missing from {name}.")
        files[path + name] = (data.replace(old_digest.encode(), new_digest.encode()), entry_mode)
    data, entry_mode = files[REGISTRY]
    line = f"/mnt/app/eso/hmi/lsd/jars/{ADDON}|{new_digest}\n".encode()
    if line not in data:
        # Keep the A8/A9 hashes so an installed earlier add-on stays a known upgrade.
        files[REGISTRY] = (data + line, entry_mode)
    return new_digest, digest(files[path + "manifest"][0])


def package(source, output, daemon, si_adapter, stage6, stage7):
    files = checked_card(source)
    factory, stock_dio, wired_dio, _ = PROFILES["cn-k0816-mu0815"]
    expected = {f"{checksum}  {name}" for name, checksum in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if set(files[PREFIX + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("Expected a CN K0816 / MU0815 SD card.")
    for feature in ("cn-media-receipt", "cn-native-pf-order", "cn-hmi-callback", "cn-drain-bound"):
        if PREFIX + feature not in files:
            raise ValueError("Expected the CN A9 drain-bound card as the source.")
    if b"[si-drain] released wireless child" not in files[PREFIX + "wireless/libsi_adapter.so"][0]:
        raise ValueError("The source card does not carry the A9 SI adapter.")

    replaced = {
        "wireless-daemon": arm_elf(daemon.read_bytes(), "wireless-daemon", (
            b"ownership confirmation after bridge READY", b"CP_CN_RECEIPT_PATH",
            b"trusting SI and the DIO owner lock", b"offer remains queued", b"next_in_ms",
        )),
        "wireless/libsi_adapter.so": arm_elf(si_adapter.read_bytes(), "libsi_adapter.so", (
            b"[si-drain] released wireless child", b"[si-drain] active=",
            b"[si-settle] device=", b"[si-publish] device=",
        )),
    }
    for name, data in replaced.items():
        files[PREFIX + name] = (data, files[PREFIX + name][1])
    for shipped, source_name in (
        ("collect-evidence.sh", "collect-evidence.sh"),
        ("cn-crash-evidence.sh", "cn-crash-evidence.sh"),
        ("boot.sh", "boot.sh"),
        ("runtime.sh", "cn-runtime.sh"),
    ):
        files[PREFIX + shipped] = ((HERE / source_name).read_bytes(), 0o100755 << 16)
    feature = "cn-hmi-settle"
    files[PREFIX + feature] = (b"Delay wireless ACTIVATE until the HMI has discovered the phone; SMI evidence.\n",
                               0o100644 << 16)
    update_payload_manifest(files, (feature,))

    record = json.loads(files[RECORD][0])
    for stage, jar in (("stage6", stage6), ("stage7", stage7)):
        jar_digest, manifest_digest = replace_callback(files, stage, jar)
        record[f"{stage}_jar_sha256"] = jar_digest
        record[f"{stage}_manifest_sha256"] = manifest_digest
    files[RECORD] = ((json.dumps(record, indent=2) + "\n").encode(), files[RECORD][1])

    readme, mode = files["README.md"]
    readme += b"""

## CN A10 HMI-settle trial

A10 fixes the start order between SI and the Porsche HMI. A newly published
wireless phone is activated only after the HMI has had 3.5 seconds to
discover it, so the HMI sees the phone connect and calls startService.
Install Wired CarPlay + Alt Screen once from this card before the trial so
PCM loads the updated HMI add-on, which records the HMI side of the start in
hmi-smi.txt. If the phone stays on loading, wait at least 30 seconds, use
Collect Wireless Evidence, wait another 30 seconds and collect again, all
before any reset or reboot.
"""
    files["README.md"] = (readme, mode)
    write_card(files, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--daemon", type=Path, required=True)
    parser.add_argument("--si-adapter", type=Path, required=True)
    parser.add_argument("--stage6-callback", type=Path, required=True)
    parser.add_argument("--stage7-callback", type=Path, required=True)
    args = parser.parse_args()
    package(args.source, args.output, args.daemon, args.si_adapter,
            args.stage6_callback, args.stage7_callback)
