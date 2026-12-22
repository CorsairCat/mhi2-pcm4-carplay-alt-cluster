#!/usr/bin/env python3
"""Repackage verified wired releases with the QNX installer lock fix."""
import argparse
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "wireless-us"))
from combine_cn import checked_card, refresh_wired_cleanup, write_card
from package import digest

RELEASES = ROOT / "private/releases"
WIRED_BASES = {
    "cn-k0816-mu0815": ("v0.4.0", "CN"),
    "eu-k5126-mu1394": ("v0.4.1", "EU"),
    "us-mu1476": ("v0.4.0", "US"),
}
RELMARK = "v0.4.2"
OLD_LOCALE = ("with Simplified Chinese, Traditional Chinese and English available. "
              "Other languages display English.")
EU_LOCALE = ("with German, French, Italian, Spanish, Simplified Chinese and "
             "Traditional Chinese available. Other languages display English.")


def replace_once(data, old, new):
    if data.count(old) != 1:
        raise ValueError(f"Expected one occurrence of {old!r}")
    return data.replace(old, new)


def require_supported_cleanup(files):
    for name, (data, _) in files.items():
        if name.endswith((".sh", ".lua", ".ksh")) and re.search(rb"\brmdir\b", data):
            raise ValueError(f"Shell cleanup still uses rmdir in {name}")


def package_wired(destination):
    destination.mkdir()
    checksums = []
    for slug, (base_version, region) in WIRED_BASES.items():
        stem = f"pcm4-{slug}-wired-alt-screen"
        source = RELEASES / base_version / f"{stem}-v0.4.0-sd.zip"
        files = checked_card(source)
        record_name = "pcm4-tests/stage6/BUILD_RECORD.json"
        record_data, record_mode = files[record_name]
        record = json.loads(record_data)
        expected_screen = f"screen PCM4_{region}_Wired_CarPlay main"
        menu = files["esd/Launcher-sda0.esd"][0].decode()
        if (record.get("release") != base_version or expected_screen not in menu or
                "wireless" in menu.lower() or any(name.startswith("pcm4-wireless/") for name in files)):
            raise ValueError(f"Unexpected wired card {source}")
        refresh_wired_cleanup(files)
        require_supported_cleanup(files)
        record["release"] = RELMARK
        record["installer_cleanup"] = "Release the shared installer lock with QNX rm."
        files[record_name] = ((json.dumps(record, indent=2) + "\n").encode(), record_mode)
        for name in ("README-INSTALL.md", "pcm4-tests/stage6/COMPLETE_INSTALL.md"):
            data, mode = files[name]
            doc = data.decode()
            header, rest = doc.split("\n", 1)
            header = replace_once(header, base_version, RELMARK)
            doc = header + "\n" + rest
            marker = "Extract the archive contents"
            doc = replace_once(doc, marker,
                "If an earlier card reported **Another CarPlay action is running** after\n"
                "installing, fully restart PCM before using this card.\n"
                + marker)
            if region == "EU":
                doc = replace_once(doc, OLD_LOCALE, EU_LOCALE)
            files[name] = (doc.encode(), mode)
        output = destination / f"{stem}-{RELMARK}-sd.zip"
        write_card(files, output)
        checksums.append(f"{digest(output.read_bytes())}  {output.name}\n")
    (destination / "SHA256SUMS.txt").write_text("".join(checksums))
    (destination / "README.md").write_text(
        "# PCM4 Wired CarPlay + Alt Screen v0.4.2\n\n"
        "The installer now clears its shared lock with QNX `rm`. The older "
        "cleanup could report an error after a successful install and block "
        "later GEM actions until the next full PCM restart.\n\n"
        "| Card | Firmware |\n"
        "| --- | --- |\n"
        "| CN | K0816 / MU0815 |\n"
        "| EU | K5126_1 / MU1394 |\n"
        "| US | K5186_1 / MU1476 |\n\n"
        "The EU card includes the v0.4.1 CAR page translations. Each ZIP "
        "contains only the wired installer and its recovery tools.\n\n"
        "If an older card left a lock, fully restart PCM first. Extract "
        "the matching ZIP to SD1 and follow `README-INSTALL.md`.\n"
    )


def package_us_combined(output):
    source = (RELEASES / "pcm4-wireless-release-2026-12-13" /
              "pcm4-us-mu1476-carplay-full-r2-gem-fix-sd.zip")
    files = checked_card(source)
    refresh_wired_cleanup(files)
    for script, old, new in (
        ("manage.sh", b'rmdir "$lock"', b'rm -rf "$lock"'),
        ("promotion-check.sh", b'rmdir "$work"', b'rm -rf "$work"'),
    ):
        name = f"pcm4-wireless/{script}"
        data, mode = files[name]
        if script.encode() in files["pcm4-wireless/payload.sha256"][0]:
            raise ValueError(f"{script} is part of the staged payload.")
        files[name] = (replace_once(data, old, new), mode)
    require_supported_cleanup(files)
    write_card(files, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("wired_output", type=Path)
    parser.add_argument("--us-combined-output", type=Path)
    args = parser.parse_args()
    package_wired(args.wired_output)
    if args.us_combined_output:
        package_us_combined(args.us_combined_output)
