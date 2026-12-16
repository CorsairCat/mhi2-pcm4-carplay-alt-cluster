#!/usr/bin/env python3
"""Report the OEM Alt Screen patch targets in an exported PCM4 HMI image."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
from zipfile import BadZipFile, ZipFile

from inspect_pcm4_hmi import ROM, ROOT


def read_table(name):
    return dict(line.split("|", 1) for line in (ROOT / "gem" / name).read_text().splitlines())


def identify(jxe):
    with ZipFile(jxe) as archive:
        members = [member for member in archive.infolist() if member.filename == "rom.classes"]
        if len(members) != 1 or members[0].file_size > 128 * 1024 * 1024:
            raise ValueError("Invalid JXE ROM member")
        rom = ROM(archive.read(members[0]))
    digest = sha256(jxe.read_bytes()).hexdigest()
    targets = read_table("hmi-class-targets.txt")
    missing = [name for name in targets if name not in rom.classes]
    classes = {}
    for name, role in targets.items():
        pointer = rom.classes.get(name)
        classes[name] = {
            "role": role,
            "present": pointer is not None,
            "rom_offset": pointer,
            "rom_size": rom.u32(pointer) if pointer is not None else None,
        }
    return {
        "jxe_sha256": digest,
        "known_reference": read_table("hmi-jxe-references.txt").get(digest),
        "total_rom_classes": rom.count,
        "classes": classes,
        "missing": missing,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("export", type=Path, help="Export folder or lsd.jxe file")
    args = parser.parse_args()
    jxe = args.export / "lsd.jxe" if args.export.is_dir() else args.export
    try:
        report = identify(jxe)
    except (OSError, ValueError, BadZipFile) as error:
        parser.exit(2, f"Could not inspect {jxe}: {error}\n")
    print(json.dumps(report, indent=2))
    return 2 if report["missing"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
