#!/usr/bin/env python3
"""Universal card: select.sh places exactly one region's files (no firmware needed).

    test_universal_select.py UNIVERSAL.zip REGION_CARD_DIR

test_universal_card.py checks the identity rows against real firmware files.
This one covers the rest without them: each profile's identity.manifest in the
SD copy is rewritten to synthetic unit files, then the card's own select.sh
runs. The activated trees must equal that region's card byte for byte, also
when switching from another region, and a GEM wired action must reach the
wired entry script. An unknown unit is refused with nothing changed.
"""
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from zipfile import ZipFile

from package_region import UNIVERSAL
from wired_names import KIT, OLD_NAME

TREES = (KIT, "pcm4-wireless/")
HERE = Path(__file__).resolve().parent


def sha(data):
    return hashlib.sha256(data).hexdigest()


def snapshot(sd):
    return {str(p.relative_to(sd)): sha(p.read_bytes()) for t in TREES for p in (sd / t).rglob("*") if p.is_file()}


def main(universal, cards):
    with tempfile.TemporaryDirectory(prefix="pcm4ac-select-") as temporary:
        work = Path(temporary)
        sd = work / "sd"
        with ZipFile(universal) as archive:
            archive.extractall(sd)
        host = work / "pcm4-verify"
        native = HERE.parent / "native"
        subprocess.run(["cc", str(native / "pcm4_verify.c"), str(native / "pcm4_identity.c"), "-o", str(host)], check=True)
        tool = sd / "pcm4-wireless/pcm4-verify"
        arm = tool.read_bytes()
        tool.write_bytes(host.read_bytes())
        tool.chmod(0o755)
        for region in UNIVERSAL:
            unit = work / region
            manifest = sd / f"pcm4-select/profiles/{region}/identity.manifest"
            rows = []
            for line in manifest.read_text().splitlines():
                if not line.startswith("#"):
                    kind, path, values = line.split(" ")
                    if kind != "opt":
                        body = f"{region} {path}\n".encode()
                        (unit / path[1:]).parent.mkdir(parents=True, exist_ok=True)
                        (unit / path[1:]).write_bytes(body)
                        line = f"{kind} {path} {sha(body)}"
                rows.append(line)
            manifest.write_text("\n".join(rows) + "\n")
            (unit / "tmp").mkdir(exist_ok=True)

        def select(root, *arguments):
            env = dict(os.environ, PCM4_SELECT_ROOT_PREFIX=str(root), PCM4_SELECT_RCC_MARKER="/nonexistent")
            return subprocess.run(["sh", str(sd / "pcm4-select/select.sh"), *arguments], env=env, text=True,
                                  capture_output=True, timeout=120)

        before = snapshot(sd)
        (work / "unknown/tmp").mkdir(parents=True)
        result = select(work / "unknown", "check")
        assert result.returncode == 2 and "matches no firmware profile" in result.stdout, result
        assert snapshot(sd) == before
        print("unknown unit refused, nothing placed:ok")
        for region in UNIVERSAL + UNIVERSAL[:1]:
            result = select(work / region, "check")
            assert result.returncode == 0 and f"Region files for {region} in place" in result.stdout, result
            card = next(Path(cards).glob(f"pcm4-{region}-wireless-carplay-v*-sd.zip"))
            with ZipFile(card) as archive:
                expected = {n: sha(archive.read(n)) for n in archive.namelist() if n.startswith(TREES)}
            found = snapshot(sd)
            assert found.pop("pcm4-wireless/pcm4-verify") == sha(tool.read_bytes())
            assert expected.pop("pcm4-wireless/pcm4-verify") == sha(arm)
            assert found == expected, set(found.items()) ^ set(expected.items())
            print(f"{region}: trees equal the region card:ok")
        # GEM wired items: wrapper -> select.sh -> the wired entry script.
        for name in ("status", "standard", "cayenne"):
            text = (sd / f"esd/scripts/pcm4-cluster-profile-{name}.sh").read_text()
            action = re.search(r'pcm4-select/select\.sh" wired (wired-cluster-profile-\w+)$', text.strip())[1]
            entry = sd / KIT / "wired/entry.sh"
            saved = entry.read_bytes()
            entry.write_text('echo "entry $1"\n')
            result = select(work / UNIVERSAL[0], "wired", action)
            # select.sh restores a damaged region file; entry.sh is common to all, so the stub runs.
            assert result.returncode == 0 and f"entry {action}" in result.stdout, result
            entry.write_bytes(saved)
            assert f"  {action}" in (sd / KIT / "wired/action.sh").read_text() or f"|{action})" in (sd / KIT / "wired/action.sh").read_text()
        for script in re.findall(r"/net/mmx/fs/sda0/([^\"]+)", (sd / "esd/Launcher-sda0.esd").read_text()):
            assert (sd / script).is_file(), script
            for target in re.findall(r"/net/mmx/fs/sda0/([^\" ]+)", (sd / script).read_text()):
                assert (sd / target).is_file(), (script, target)
        assert not [n for n in ZipFile(universal).namelist() if OLD_NAME.search(n.encode())]
        print("every GEM item reaches an existing script; wired items reach the wired entry:ok")
    print("PASS: universal card selection, all profiles")


if __name__ == "__main__":
    main(Path(sys.argv[1]), Path(sys.argv[2]))
