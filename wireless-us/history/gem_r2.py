#!/usr/bin/env python3
"""Update the SD launcher of a regional Full R2 card without replacing its trial payload."""
import argparse
from pathlib import Path

from combine_cn import COMBINED, checked_card, write_card
from refresh_qnx_shell import refresh_qnx_shell
from package import HERE, PROFILES, SD


def add_gem_logging(files):
    prefix = "pcm4-wireless/"
    for name in ("entry.sh", "manage.sh", "promotion-check.sh"):
        files[prefix + name] = ((HERE / name).read_bytes(), 0o100755 << 16)
    for action in ("backup", "test", "install", "reset", "status"):
        name = f"esd/scripts/pcm4-wireless-{action}.sh"
        wrapper = f'#!/bin/sh\nexec /bin/sh "{SD}/pcm4-wireless/entry.sh" {action}\n'
        files[name] = (wrapper.encode(), 0o100755 << 16)
    menu_name = "esd/Launcher-sda0.esd"
    menu, mode = files[menu_name]
    marker = b'    label "Install Wireless CarPlay"\r\n\r\n'
    if menu.count(marker) != 1:
        raise ValueError("Expected one Wireless Install entry")
    status = (
        f'script\r\n    value sys 1 0x0100 "{SD}/esd/scripts/pcm4-wireless-status.sh"\r\n'
        '    label "Wireless Install status"\r\n\r\n'
    ).encode()
    files[menu_name] = (menu.replace(marker, marker + status), mode)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--profile", choices=COMBINED, default="us-mu1476")
    args = parser.parse_args()
    files = checked_card(args.source)
    factory, stock_dio, wired_dio, _ = PROFILES[args.profile]
    screen, readme = COMBINED[args.profile]
    expected = {f"{digest}  {name}" for name, digest in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    actual = set(files["pcm4-wireless/factory.sha256"][0].decode().splitlines())
    menu = files["esd/Launcher-sda0.esd"][0]
    if (actual != expected or f"screen {screen} main\r\n".encode() not in menu or
            "pcm4-wireless/cn-firewall.sh" not in files):
        raise ValueError(f"Expected a {args.profile} Full R2 source")
    add_gem_logging(files)
    files["README.md"] = (
        (HERE.parent / "docs" / readme).read_bytes(),
        files["README.md"][1],
    )
    refresh_qnx_shell(files)
    write_card(files, args.output)
