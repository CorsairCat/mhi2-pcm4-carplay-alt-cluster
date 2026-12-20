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
The export takes several minutes. Wait for the completion message before
removing the card. Allow at least 400 MB of free space for each export.

The export lets a new firmware train be ported without the update package.
It writes only to SD1 and contains:

- `version.txt`: the train and main-unit lines read from the unit, plus the
  application image's build labels. Other lines of the version table can
  hold unit serials and are not exported.
- Named files used by the build tools: DIO, AirPlay, the HMI launcher and
  JXE, video and network libraries, Bluetooth, Smartphone Integrator, the
  Marvell Wi-Fi driver, radio firmware, firewall profiles, and the libraries
  and DIO configuration the wireless stack loads (libutil, nvmedia audio,
  mDNS, screen).
- `tree/`: the porting set, a mirror of the stock binaries, libraries and
  configuration (`/mnt/app/eso/bin`, `eso/lib`, `eso/production`,
  `eso/hmi/lsd` without artwork, `/mnt/app/armle`, `root/lib-target`,
  `root/bin-target`, radio firmware, `/mnt/system/etc`, `/etc/eso` and
  `/proc/boot`), with absolute paths kept.
- `inventory-*.txt`: names and sizes for the rest of the image,
  `processes.txt`: running executable names only, `ports.txt`, and
  `porting-summary.txt`.

The export never reads `/mnt/persist` (pairings, unit data) except the
saved firewall originals, and skips this project's installs, hotspot and
account configuration, private keys and certificates, password files,
core dumps, HMI artwork, fonts, navigation and speech data. Process
arguments are not exported because the HMI command line carries the VIN.

`hmi-classes.txt` lists the OEM classes the Alt Screen and wireless CarPlay
add-ons patch. GEM matches the exported JXE to a reviewed CN, EU or US
reference. For an unfamiliar JXE, the report lists the expected targets.
The project tool `tools/identify_pcm4_hmi_classes.py` checks the actual
class directory in the returned export.

Return the entire new folder under `pcm4-firmware/exports/` privately. Keep an
incomplete export too. `SHA256SUMS` covers every copied file, `sources.txt`
lists source paths and missing files, and `tree-failures.txt` lists copies
that failed. Optional files differ between firmware variants. These exports
contain OEM firmware. Keep them out of public repositories.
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
