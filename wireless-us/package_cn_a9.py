#!/usr/bin/env python3
"""Build the CN A9 drain-bound card from the verified A8 admission card.

A9 keeps the A8 receiver hook and admission logic. It replaces:
- wireless-daemon: trusts SI global idle after 10 s when the drained child
  PID still answers kill(0), and repeats the cleanup warning every 30 s;
- wireless/libsi_adapter.so: bounds a wireless drain whose child PID still
  answers kill(0) at 10 s of native idle, and logs [si-drain] transitions;
- the CN Bluetooth callback add-ons: log class load and the first callback;
- evidence, boot and runtime shell scripts.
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
PROBE = {"local/pcm4/CnBluetoothProbe.class", "local/pcm4/CnBluetoothProbe$Event.class"}


def arm_elf(data, name, markers):
    if not data.startswith(b"\x7fELF\x01\x01") or data[18:20] != b"\x28\x00":
        raise ValueError(f"{name} is not a QNX ARM ELF.")
    missing = [marker for marker in markers if marker not in data]
    if missing:
        raise ValueError(f"{name} lacks the A9 build markers {missing}.")
    return data


def replace_callback(files, stage, jar):
    path = f"pcm4-tests/{stage}/full/"
    old, mode = files[path + ADDON]
    new = jar.read_bytes()
    with ZipFile(BytesIO(old)) as source, ZipFile(BytesIO(new)) as built:
        names = source.namelist()
        if built.namelist() != names or not PROBE <= set(names):
            raise ValueError(f"The {stage} add-on entries differ from the A8 callback add-on.")
        changed = {name for name in names if source.read(name) != built.read(name)}
        if not changed or not changed <= PROBE:
            raise ValueError(f"The {stage} add-on changes more than the probe helper: {sorted(changed)}")
        if b"callback class loaded" not in built.read("local/pcm4/CnBluetoothProbe.class"):
            raise ValueError(f"The {stage} probe lacks the class-load evidence line.")
    old_digest, new_digest = digest(old), digest(new)
    files[path + ADDON] = (new, mode)
    for name in ("manifest", "SHA256SUMS"):
        data, entry_mode = files[path + name]
        if data.count(old_digest.encode()) != 1:
            raise ValueError(f"The A8 {stage} add-on hash is missing from {name}.")
        files[path + name] = (data.replace(old_digest.encode(), new_digest.encode()), entry_mode)
    data, entry_mode = files[REGISTRY]
    line = f"/mnt/app/eso/hmi/lsd/jars/{ADDON}|{new_digest}\n".encode()
    if line not in data:
        # Keep the A8 hash so an installed A8 add-on stays a known upgrade.
        files[REGISTRY] = (data + line, entry_mode)
    return new_digest, digest(files[path + "manifest"][0])


def package(source, output, daemon, si_adapter, stage6, stage7):
    files = checked_card(source)
    factory, stock_dio, wired_dio, _ = PROFILES["cn-k0816-mu0815"]
    expected = {f"{checksum}  {name}" for name, checksum in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if set(files[PREFIX + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("Expected a CN K0816 / MU0815 SD card.")
    for feature in ("cn-media-receipt", "cn-native-pf-order", "cn-hmi-callback"):
        if PREFIX + feature not in files:
            raise ValueError("Expected the CN A8 admission card as the source.")
    if b"ownership confirmation after bridge READY" not in files[PREFIX + "wireless-daemon"][0]:
        raise ValueError("The source card does not carry the A8 admission daemon.")

    replaced = {
        "wireless-daemon": arm_elf(daemon.read_bytes(), "wireless-daemon", (
            b"ownership confirmation after bridge READY", b"CP_CN_RECEIPT_PATH",
            b"trusting SI and the DIO owner lock", b"offer remains queued",
        )),
        "wireless/libsi_adapter.so": arm_elf(si_adapter.read_bytes(), "libsi_adapter.so", (
            b"[si-drain] released wireless child", b"[si-drain] active=",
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
    feature = "cn-drain-bound"
    files[PREFIX + feature] = (b"Bound SI wireless drain and A9 evidence collection.\n", 0o100644 << 16)
    update_payload_manifest(files, (feature,))

    record = json.loads(files[RECORD][0])
    for stage, jar in (("stage6", stage6), ("stage7", stage7)):
        jar_digest, manifest_digest = replace_callback(files, stage, jar)
        record[f"{stage}_jar_sha256"] = jar_digest
        record[f"{stage}_manifest_sha256"] = manifest_digest
    files[RECORD] = ((json.dumps(record, indent=2) + "\n").encode(), files[RECORD][1])

    readme, mode = files["README.md"]
    readme += b"""

## CN A9 drain-bound trial

A9 keeps the A8 admission logic. A failed receiver START no longer leaves
wireless blocked until a PCM restart: once SI reports native idle, a drained
receiver whose PID still answers is released after 10 seconds. If the phone
stays on loading, wait at least 30 seconds, use Collect Wireless Evidence,
wait another 30 seconds and collect again, all before any reset or reboot.
Install Wired CarPlay + Alt Screen once from this card before the trial so
PCM loads the updated Bluetooth callback evidence. The newest
wireless-evidence folder adds si-log-tail.txt and native-crash/retained-pids.txt.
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
