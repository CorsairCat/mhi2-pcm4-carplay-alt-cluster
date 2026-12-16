#!/usr/bin/env python3
"""Build a standalone GEM firmware export SD card using released QNX tools."""
import argparse
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "wireless-us"))
from combine_cn import checked_card, write_card

SD = "/net/mmx/fs/sda0"
WRAPPER = "esd/scripts/pcm4-export-firmware.sh"
COLLECTOR = "pcm4-firmware/export.sh"
MENU = (
    "screen PCM4_Firmware_Export main\n\n"
    "script\n"
    f'    value sys 1 0x0100 "{SD}/{WRAPPER}"\n'
    '    label "Export firmware files to SD1"\n\n'
)
README = """# PCM4 firmware export

Extract this ZIP to the root of a separate FAT32 SD card, then put it in SD1.
In GEM, open **PCM4 Firmware Export** and select **Export firmware files to SD1**.
Wait for the completion message before removing the card. Allow at least
150 MB of free space for each export.

The action reads a fixed list of factory application, HMI and library files.
Wireless inputs include Bluetooth, Smartphone Integrator, the Marvell Wi-Fi
driver, SDIO and network binaries, radio firmware and named firewall profiles.
It writes only to SD1. Where local backup copies exist, it exports the
saved launchers, wireless executables and firewall profiles separately from
the live files.

`hmi-classes.txt` lists the four OEM classes the current Alt Screen port
patches. GEM verifies their presence by matching the exported JXE to a
reviewed CN, EU or US reference. For an unfamiliar JXE, the report lists
expected targets. The project tool `tools/identify_pcm4_hmi_classes.py`
can check the actual class directory in the returned export.

Return the entire new folder under `pcm4-firmware/exports/` privately, along
with the full firmware train and MU shown on the PCM version screen. Keep an
incomplete export too. The folder holds the copied files, their SHA-256
checksums, the source paths and a list of missing files. Wireless files are
optional because firmware variants may carry different subsets. Check
`sources.txt` for availability even when the export reports COMPLETE. These
exports contain OEM firmware. Keep them out of public repositories.
"""


def build_card(wired_release, output):
    wired = checked_card(wired_release)
    collector = ROOT / "gem/export-firmware.sh"
    subprocess.run(["sh", "-n", str(collector)], check=True)
    files = {
        "esd/Launcher-sda0.esd": (MENU.replace("\n", "\r\n").encode(), 0o100644 << 16),
        WRAPPER: (f'#!/bin/sh\nexec /bin/sh "{SD}/{COLLECTOR}"\n'.encode(), 0o100755 << 16),
        COLLECTOR: (collector.read_bytes(), 0o100755 << 16),
        "pcm4-firmware/pcm4-verify": wired["pcm4-tests/integration/pcm4-verify"],
        "pcm4-firmware/pcm4tools.exe": wired["pcm4-tests/pcm4tools.exe"],
        "README.md": (README.encode(), 0o100644 << 16),
    }
    for name in ("hmi-class-targets.txt", "hmi-jxe-references.txt"):
        files[f"pcm4-firmware/{name}"] = ((ROOT / "gem" / name).read_bytes(), 0o100644 << 16)
    write_card(files, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("wired_release", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    build_card(args.wired_release, args.output)
