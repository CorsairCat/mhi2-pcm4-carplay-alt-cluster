#!/usr/bin/env python3
"""Refresh the Full R2 shell scripts without rebuilding the regional binaries."""
import argparse
from io import BytesIO
import json
from pathlib import Path
import re
from zipfile import ZipFile

from combine_cn import checked_card, refresh_wired_cleanup, write_card
from package import HERE, PROFILES, SD, digest


def update_payload_manifest(files, new_names=()):
    prefix = "pcm4-wireless/"
    manifest = prefix + "payload.sha256"
    names = {line.split("  ", 1)[1] for line in files[manifest][0].decode().splitlines()}
    names.update(new_names)
    files[manifest] = (
        "".join(f"{digest(files[prefix + name][0])}  {name}\n" for name in sorted(names)).encode(),
        files[manifest][1],
    )


def add_cn_pairing_retry(files, daemon, btstack):
    prefix = "pcm4-wireless/"
    factory, stock_dio, wired_dio, _ = PROFILES["cn-k0816-mu0815"]
    expected = {f"{checksum}  {name}" for name, checksum in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if (set(files[prefix + "factory.sha256"][0].decode().splitlines()) != expected or
            prefix + "cn-native-pf-order" not in files):
        raise ValueError("Expected a CN MU0815 card with native PF ordering.")

    daemon_data, btstack_data = daemon.read_bytes(), btstack.read_bytes()
    for data in (daemon_data, btstack_data):
        if not data.startswith(b"\x7fELF\x01\x01") or data[18:20] != b"\x28\x00":
            raise ValueError("Expected QNX ARM Bluetooth and daemon binaries.")
    if (b"PCM has no Audi Java settings server" not in daemon_data or
            b"no car uplink at startup; proceeding on 0x8022" not in daemon_data or
            b"BTGX" not in btstack_data):
        raise ValueError("Missing CN settings mode, uplink fallback or Bluetooth graft.")

    updated = {
        "runtime.sh": ((HERE / "cn-runtime.sh").read_bytes(), 0o100755 << 16),
        "wireless-daemon": (daemon_data, 0o100755 << 16),
        "wireless/btstack": (btstack_data, 0o100755 << 16),
        "cn-pairing-retry": (b"CN Bluetooth pairing retry trial.\n", 0o100644 << 16),
    }
    for name, entry in updated.items():
        files[prefix + name] = entry
    update_payload_manifest(files, updated)
    readme, mode = files["README.md"]
    files["README.md"] = (readme + (
        b"\nCN pairing trial: use a fresh Bluetooth pairing from the unlocked iPhone\n"
        b"with USB unplugged and Wi-Fi enabled. Let the iPhone join Wi-Fi during\n"
        b"CarPlay setup. Record whether Use CarPlay appears and collect wireless\n"
        b"evidence before Reset. If another wireless candidate is staged, Reset it\n"
        b"with its matching card and restart before testing this candidate.\n"
    ), mode)


def add_cn_hmi_callback(files, stage6, stage7):
    prefix = "pcm4-wireless/"
    if prefix + "cn-pairing-retry" not in files or b"[si-admission] START" not in files[prefix + "wireless-daemon"][0]:
        raise ValueError("Expected a CN pairing trial daemon with receiver admission logging.")
    addon = "pcm4-cluster-addon.jar"
    registry = "pcm4-tests/stage6/known-variants.manifest"
    record_path = "pcm4-tests/stage6/BUILD_RECORD.json"
    record = json.loads(files[record_path][0])
    callbacks = {
        "de/audi/app/bluetooth/core/BluetoothDSIListener.class",
        "local/pcm4/CnBluetoothProbe.class",
        "local/pcm4/CnBluetoothProbe$Event.class",
    }
    for stage, jar in (("stage6", stage6), ("stage7", stage7)):
        path = f"pcm4-tests/{stage}/full/"
        old, mode = files[path + addon]
        new = jar.read_bytes()
        with ZipFile(BytesIO(old)) as source, ZipFile(BytesIO(new)) as built:
            previous = set(source.namelist())
            if (len(built.namelist()) != len(set(built.namelist()))
                    or set(built.namelist()) != previous | callbacks
                    or any(source.read(name) != built.read(name) for name in previous)):
                raise ValueError(f"Unexpected changes in the CN {stage} HMI add-on.")
        old_digest, new_digest = digest(old), digest(new)
        files[path + addon] = (new, mode)
        for name in ("manifest", "SHA256SUMS"):
            data, mode = files[path + name]
            if data.count(old_digest.encode()) != 1:
                raise ValueError(f"Original CN {stage} add-on hash missing from {name}.")
            files[path + name] = (data.replace(old_digest.encode(), new_digest.encode()), mode)
        data, mode = files[registry]
        files[registry] = (data + f"/mnt/app/eso/hmi/lsd/jars/{addon}|{new_digest}\n".encode(), mode)
        record[f"{stage}_jar_sha256"] = new_digest
        record[f"{stage}_manifest_sha256"] = digest(files[path + "manifest"][0])
    files[record_path] = ((json.dumps(record, indent=2) + "\n").encode(), files[record_path][1])
    feature = "cn-hmi-callback"
    files[prefix + feature] = (b"Enable the CN Bluetooth callback for the active wireless trial.\n", 0o100644 << 16)
    update_payload_manifest(files, (feature,))
    readme, mode = files["README.md"]
    # Supersede the phone-first workflow used while PCM had no pairing callback.
    before = b"\nCN pairing trial: use a fresh Bluetooth pairing"
    readme = readme.split(before, 1)[0]
    readme += (
        b"\nCN Bluetooth callback and receiver retry trial\n"
        b"\nIf an older trial is staged, choose Reset to Working Wired CarPlay\n"
        b"using its matching SD card, then reboot the PCM. With this SD card,\n"
        b"install Wired CarPlay + Alt Screen to update the Java callback. The\n"
        b"alternative wired install without the CAR page also includes it.\n"
        b"Choose Test Wireless CarPlay, then reboot the PCM to start the trial.\n"
        b"Pair from PCM with USB unplugged and Bluetooth and Wi-Fi enabled on\n"
        b"the iPhone. Let CarPlay handle the Wi-Fi connection. Collect Wireless\n"
        b"Evidence before any rollback. Report the prompt and whether CarPlay\n"
        b"started. To exercise reconnect on the trial boot, leave the phone\n"
        b"paired when you first reboot into the trial. A trial lasts one boot.\n"
    )
    if b"offer deferred for SI cleanup" in files[prefix + "wireless-daemon"][0]:
        readme += (
            b"\nA reconnect can wait up to 12 seconds for SI receiver cleanup.\n"
            b"If cleanup remains pending, the trial drops that Bluetooth link's\n"
            b"CarPlay offer and permits normal Bluetooth fallback. Collect\n"
            b"Wireless Evidence before resetting to preserve the handoff log.\n"
            b"While testing the automatic prompt, keep the phone unlocked with\n"
            b"Bluetooth and Wi-Fi on and USB unplugged. In the evidence, look\n"
            b"for the callback or RFCOMM connection, 0x5703 Wi-Fi config, 0x4300\n"
            b"wireless availability, then receiver READY and StartSession. Note\n"
            b"whether and when the iPhone asks to use CarPlay.\n"
        )
    files["README.md"] = (readme, mode)


def refresh_qnx_shell(files, verifier=None):
    prefix = "pcm4-wireless/"
    saved = prefix + "saved-readback.sh" in files
    install_only = prefix + "cn-firewall-saved.sh" in files
    refresh_wired_cleanup(files)
    scripts = {name: name for name in (
        "boot.sh", "cn-firewall.sh", "collect-evidence.sh", "entry.sh", "manage.sh",
        "promotion-check.sh", "qnx-tools.sh"
    )}
    if saved:
        scripts.update({
            "saved-readback.sh": "promotion-check.sh",
            "saved-profiles.sh": "saved-profiles.sh",
        })
        firewall = "cn-firewall-saved.sh" if install_only else "cn-firewall.sh"
        scripts[firewall] = "cn-firewall-saved.sh"
    for name, source in scripts.items():
        files[prefix + name] = ((HERE / source).read_bytes(), 0o100755 << 16)
    if verifier is not None:
        data = verifier.read_bytes()
        if not data.startswith(b"\x7fELF\x01\x01") or data[18:20] != b"\x28\x00" or b"--same\x00" not in data:
            raise ValueError("Expected the QNX ARM verifier with file comparison support.")
        files[prefix + "pcm4-verify"] = (data, 0o100755 << 16)
    update_payload_manifest(files, ("pcm4-verify", "qnx-tools.sh"))
    if saved:
        manifest = prefix + "saved-pf.sha256"
        names = {line.split("  ", 1)[1] for line in files[manifest][0].decode().splitlines()}
        names.update(("pcm4-verify", "qnx-tools.sh"))
        files[manifest] = (
            "".join(f"{digest(files[prefix + name][0])}  {name}\n" for name in sorted(names)).encode(),
            files[manifest][1],
        )
    for name, (body, _) in files.items():
        if name.startswith(prefix) and name.endswith(".sh"):
            missing = re.search(rb"\b(?:cmp|date|printf|rmdir|tr)\b", body)
            if missing:
                raise ValueError(f"{name} uses an unavailable normal-shell command: {missing[0]!r}")


def add_field_actions(files):
    menu_path = "esd/Launcher-sda0.esd"
    menu, mode = files[menu_path]
    marker = b'    label "Wireless Install status"\r\n\r\n'
    if menu.count(marker) != 1:
        raise ValueError("Expected the Wireless Install status entry.")
    actions = (
        ("pcm4-wireless-collect.sh", "Collect Wireless Evidence", "pcm4-wireless/entry.sh", " collect"),
        ("pcm4-wireless-sd-check.sh", "Verify SD1 writes", "pcm4-tests/sd-rw.sh", ""),
    )
    menu_items = b""
    for name, label, script, argument in actions:
        path = f"esd/scripts/{name}"
        if path in files or script not in files:
            raise ValueError(f"Unexpected field action or missing script: {script}")
        files[path] = (f'#!/bin/sh\nexec /bin/sh "{SD}/{script}"{argument}\n'.encode(), 0o100755 << 16)
        menu_items += (
            f'script\r\n    value sys 1 0x0100 "{SD}/{path}"\r\n'
            f'    label "{label}"\r\n\r\n'
        ).encode()
    if "pcm4-tests/sdprobe.exe" not in files:
        raise ValueError("SD1 probe is missing.")
    files[menu_path] = (menu.replace(marker, marker + menu_items), mode)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--verifier", type=Path)
    parser.add_argument("--field-check", action="store_true")
    parser.add_argument("--cn-pairing-retry", nargs=2, type=Path, metavar=("DAEMON", "BTSTACK"))
    parser.add_argument("--cn-hmi-callback", nargs=2, type=Path, metavar=("STAGE6_JAR", "STAGE7_JAR"))
    args = parser.parse_args()
    files = checked_card(args.source)
    if args.cn_pairing_retry is not None:
        add_cn_pairing_retry(files, *args.cn_pairing_retry)
    if args.cn_hmi_callback is not None:
        add_cn_hmi_callback(files, *args.cn_hmi_callback)
    refresh_qnx_shell(files, args.verifier)
    if args.field_check:
        add_field_actions(files)
    write_card(files, args.output)
