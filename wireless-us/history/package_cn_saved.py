#!/usr/bin/env python3
"""Package Full R2 with the four saved regional firewall profiles."""
import argparse
from pathlib import Path

from combine_cn import checked_card, write_card
from refresh_qnx_shell import refresh_qnx_shell
from package import HERE, PROFILES as REGIONS, SD, digest


# Fixed payload spans in the CN K0816 MU0815 efs-system flash images.
PROFILES = {
    "pf.conf": (0xF4C8C, 0xF7A40, 10094, "8f494b26297d127fa87d2b3bd90d2584bc67b61b1b40d521c2f27125b689b460"),
    "pf.mlan0.conf": (0xF1E84, 0xF4AC0, 11080, "a83b8f27e3686b9fdde9656512eb9cfe13311a8c2992ef4ae6f910d08e70ad6e"),
    "pf.ppp0.conf": (0xE0028, 0xE2700, 10070, "d4e8c1111a29d69a7541d812e573e5db885136bd1bb9e2f67305bdefb0b3e144"),
    "pf.ecm0.conf": (0xEE13C, 0xF0CC0, 10438, "61240d8e7d4696c5d3f6deab1a851782d9285ad939720e29d4b695fb05709546"),
}
# MU1476 efs-system, independently pinned for the 50 and 70 image layouts.
US_PROFILES = {
    "pf.conf": (0x16F24, 0x17780, 10144, "ced7fda7b7a5ba36a1814afe2e77b5efa73b39ea169e6a011b887a8fc866d898"),
    "pf.mlan0.conf": (0x035E8, 0x039C0, 11129, "fccd81d51f5feed34eabce4727ea9c95abf3c8dbc088003ebb3ae15863b75914"),
    "pf.ppp0.conf": (0x00484, 0x00700, 10119, "a2e4ad890a95d4185972ad4517b094a2390bb1a98d158243cc086d12946ed458"),
    "pf.ecm0.conf": (0x10B50, 0x11200, 10487, "02fc8647b9b2e58ebdc740b5235db40f0479cdc482b3b298945f7e35b3998d9d"),
}
FENCE = b"block in quick on $wlan_if from any to ($wlan_if)\n"
ATTACH = (
    b'anchor "PCM4WirelessCarPlay" in on uap0 inet from (uap0:network) to any\n'
    b'load anchor "PCM4WirelessCarPlay" from "/etc/pcm4-carplay-pf.conf"\n'
)


def package_saved(source, image50, image70, output, runtime_output=None, *,
                  install_only=False, uplink_daemon=None, channel_autoconf=None,
                  profile="cn-k0816-mu0815"):
    files = checked_card(source)
    prefix = "pcm4-wireless/"
    identities, stock_dio, wired_dio, _ = REGIONS[profile]
    us = profile == "us-mu1476"
    factory = {f"{checksum}  {name}" for name, checksum in identities.items()}
    factory.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if set(files[prefix + "factory.sha256"][0].decode().splitlines()) != factory:
        raise ValueError(f"Expected a {profile} card.")
    menu_path = "esd/Launcher-sda0.esd"
    menu, menu_mode = files[menu_path]
    region = "US" if us else "CN"
    if (f"screen PCM4_{region}_CarPlay main\r\n".encode() not in menu or
            b'label "Wireless Install status"' not in menu):
        raise ValueError(f"Expected {region} Full R2 with the updated GEM launcher.")
    executable = 0o100755 << 16
    regular = 0o100644 << 16
    refresh_qnx_shell(files)
    if runtime_output is not None:
        write_card(dict(files), runtime_output)

    images = image50.read_bytes(), image70.read_bytes()
    firewall = "cn-firewall-saved.sh" if install_only else "cn-firewall.sh"
    additions = {
        firewall: (HERE / "cn-firewall-saved.sh").read_bytes(),
        "saved-readback.sh": (HERE / "promotion-check.sh").read_bytes(),
        "saved-profiles.sh": (HERE / "saved-profiles.sh").read_bytes(),
        "saved-pf/pcm4-carplay-pf.conf": files[prefix + "cn-firewall.rules"][0],
    }
    if not us:
        additions["cn-native-pf-order"] = b"Wait for the native CN network startup before querying live PF.\n"
    if uplink_daemon is not None:
        data = uplink_daemon.read_bytes()
        if not data.startswith(b"\x7fELF\x01\x01") or data[18:20] != b"\x28\x00" or (
                b"no car uplink at startup; proceeding on 0x8022" not in data):
            raise ValueError("Expected the rebuilt ARM daemon with local-only uplink fallback.")
        additions["wireless-daemon"] = data
    if channel_autoconf is not None:
        data = channel_autoconf.read_bytes()
        if digest(data) != "5ceb91eb70895ee79e33d48c27ef2837f662d569dd0aa33d18ad6f799bb401c5":
            raise ValueError("Expected the verified ARM autoconf build with the channel-format fix.")
        additions["wireless_autoconf"] = data
    if us:
        runtime = files[prefix + "runtime.sh"][0]
        old = b"\nunset LD_PRELOAD\n"
        if runtime.count(old) != 1:
            raise ValueError("Expected the US Full R2 runtime with its original identity check.")
        additions["runtime.sh"] = runtime.replace(old, b"\nunset LD_PRELOAD 2>/dev/null || :\n")
        additions["carplay-child.sh"] = (HERE / "carplay-child.sh").read_bytes()
    profiles = US_PROFILES if us else PROFILES
    for name, (offset50, offset70, length, checksum) in profiles.items():
        stock = images[0][offset50:offset50 + length]
        twin = images[1][offset70:offset70 + length]
        if stock != twin or digest(stock) != checksum:
            raise ValueError(f"Unexpected stock bytes in {name}.")
        if stock.count(FENCE) != 1 or b"PCM4WirelessCarPlay" in stock:
            raise ValueError(f"Unexpected hotspot fence in {name}.")
        above = stock.split(FENCE, 1)[0]
        for rule in (b'wlan_if    = "uap0"\n',
                     b"block in quick on $wlan_if from <blacklist>\n",
                     b"block in quick on $wlan_if inet from !($wlan_if:network) to any\n"):
            if above.count(rule) != 1:
                raise ValueError(f"Missing hotspot restriction in {name}: {rule!r}")
        additions[f"saved-pf/stock/{name}"] = stock
        additions[f"saved-pf/modified/{name}"] = stock.replace(FENCE, ATTACH + FENCE)

    payload = dict(
        (name, checksum) for checksum, name in (
            row.split("  ", 1) for row in files[prefix + "payload.sha256"][0].decode().splitlines()
        )
    )
    for name, data in additions.items():
        mode = executable if name.endswith(".sh") or name in ("wireless-daemon", "wireless_autoconf") else regular
        files[prefix + name] = (data, mode)
        payload[name] = digest(data)
    for name, checksum in payload.items():
        if digest(files[prefix + name][0]) != checksum:
            raise ValueError(f"Payload checksum mismatch for {name}.")
    manifest = "".join(f"{checksum}  {name}\n" for name, checksum in sorted(payload.items()))
    files[prefix + "payload.sha256"] = (manifest.encode(), regular)
    profile_manifest = "".join(
        f"{payload[name]}  {name}\n" for name in sorted(additions)
        if name == "saved-profiles.sh" or name.startswith("saved-pf/")
    )
    files[prefix + "saved-pf.sha256"] = (profile_manifest.encode(), regular)

    if not install_only:
        card_script = "esd/scripts/pcm4-wireless-firewall-restore.sh"
        files[card_script] = (
            f'#!/bin/sh\nexec /bin/sh "{SD}/pcm4-wireless/entry.sh" firewall-restore\n'.encode(),
            executable,
        )
        marker = b'    label "Reset to Working Wired CarPlay"\r\n\r\n'
        if menu.count(marker) != 1:
            raise ValueError("Expected exactly one Wireless Reset entry.")
        restore = (
            f'script\r\n    value sys 1 0x0100 "{SD}/{card_script}"\r\n'
            f'    label "Restore factory {region} firewall"\r\n\r\n'
        ).encode()
        files[menu_path] = (menu.replace(marker, marker + restore), menu_mode)
    if us:
        readme_name = "US_MU1476_RUNTIME_TRIAL.md" if install_only else "US_MU1476_SAVED_FIREWALL.md"
    else:
        readme_name = "CN_MU0815_RUNTIME_TRIAL.md" if install_only else "CN_MU0815_SAVED_FIREWALL.md"
    readme = (HERE.parent / "docs" / readme_name).read_bytes()
    if uplink_daemon is not None:
        readme += (
            b"\nAfter HMI startup, this build starts local CarPlay discovery immediately\n"
            b"if the PCM reports no internet uplink. The runtime log records\n"
            b"`no car uplink at startup; proceeding on 0x8022` when it takes this path.\n"
            b"The car's internet sharing setting is preserved.\n"
        )
    if not us:
        readme += b"\n\n" + files["README.md"][0]
    files["README.md"] = (readme, regular)
    refresh_qnx_shell(files)
    write_card(files, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "image50", "image70", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--runtime-output", type=Path)
    parser.add_argument("--install-only", action="store_true", help="Use saved firewall profiles only after Install.")
    parser.add_argument("--uplink-daemon", type=Path, help="QNX daemon built with local-only-without-uplink.")
    parser.add_argument("--channel-autoconf", type=Path, help="Verified wireless_autoconf with the channel-format fix.")
    parser.add_argument("--profile", choices=REGIONS, default="cn-k0816-mu0815")
    args = parser.parse_args()
    package_saved(args.source, args.image50, args.image70, args.output, args.runtime_output,
                  install_only=args.install_only, uplink_daemon=args.uplink_daemon,
                  channel_autoconf=args.channel_autoconf, profile=args.profile)
