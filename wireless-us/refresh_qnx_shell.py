#!/usr/bin/env python3
"""Refresh the Full R2 shell scripts without rebuilding the regional binaries."""
import argparse
from pathlib import Path
import re

from combine_cn import checked_card, refresh_wired_cleanup, write_card
from package import HERE, SD, digest


def update_payload_manifest(files, new_names=()):
    prefix = "pcm4-wireless/"
    manifest = prefix + "payload.sha256"
    names = {line.split("  ", 1)[1] for line in files[manifest][0].decode().splitlines()}
    names.update(new_names)
    files[manifest] = (
        "".join(f"{digest(files[prefix + name][0])}  {name}\n" for name in sorted(names)).encode(),
        files[manifest][1],
    )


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
    manifest = prefix + "payload.sha256"
    names = {line.split("  ", 1)[1] for line in files[manifest][0].decode().splitlines()}
    names.update(("pcm4-verify", "qnx-tools.sh"))
    files[manifest] = (
        "".join(f"{digest(files[prefix + name][0])}  {name}\n" for name in sorted(names)).encode(),
        files[manifest][1],
    )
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
    args = parser.parse_args()
    files = checked_card(args.source)
    refresh_qnx_shell(files, args.verifier)
    if args.field_check:
        add_field_actions(files)
    write_card(files, args.output)
