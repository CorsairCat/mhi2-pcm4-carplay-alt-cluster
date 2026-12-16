#!/usr/bin/env python3
"""Check the full card's backup and wired/wireless sequencing on a host."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from zipfile import ZipFile


def exercise(card, firmware, stock, old_jar, work, menu_name):
    sd = work / "sd"
    unit = work / "unit"
    with ZipFile(card) as archive:
        archive.extractall(sd)
        menu = archive.read("esd/Launcher-sda0.esd").split(f"screen {menu_name} main\r\n".encode(), 1)[1]
        for label in (
            "Back up CarPlay recovery files", "Install Wired CarPlay + Alt Screen",
            "Install Alt Screen without CAR page", "Restore Stock CarPlay Files",
            "Test Wireless CarPlay", "Install Wireless CarPlay", "Reset to Working Wired CarPlay",
        ):
            assert menu.count(f'label "{label}"'.encode()) == 1, label
    project = sd / "pcm4-tests"
    apps = unit / "mnt/app/eso/bin/apps"
    lsd = unit / "mnt/app/eso/hmi/lsd"
    lib = unit / "mnt/app/eso/lib"
    run = unit / "ramdisk/var/run"
    for directory in (apps, lsd / "jars", lib, run, unit / "tmp", unit / "mnt/app/root"):
        directory.mkdir(parents=True)
    wireless = sd / "pcm4-wireless"
    saved_profiles = wireless / "saved-pf/stock"
    if saved_profiles.is_dir():
        shutil.copytree(saved_profiles, unit / "mnt/system/etc")
        parser = unit / "mnt/app/armle/sbin/pfctl"
        parser.parent.mkdir(parents=True)
        parser.write_text('#!/bin/sh\n[ "$#" = 4 ] && [ "$1" = -n ] && [ "$2" = -R ] && [ "$3" = -f ] && [ -s "$4" ]\n')
        parser.chmod(0o755)
    originals = {}
    for name in ("dio_manager", "btstack", "smartphone_integrator"):
        originals[apps / name] = stock / name
    originals[lsd / "lsd.sh"] = firmware / "app50/files/eso/hmi/lsd/lsd.sh"
    originals[lib / "libairplay.so"] = stock / "libairplay.so"
    for target, source in originals.items():
        shutil.copyfile(source, target)
    for name, source in (
        ("eso/lib/libairplay.so", stock / "libairplay.so"),
        ("armle/lib/libnvss_video.so", firmware / "app50/files/armle/lib/libnvss_video.so"),
        ("ifs/lsd.jxe", firmware / "mifs50/files/ifs/lsd.jxe"),
    ):
        target = unit / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)

    native = Path(__file__).resolve().parents[1] / "native"
    verifier = project / "integration/pcm4-verify"
    subprocess.run(["cc", str(native / "pcm4_verify.c"), str(native / "pcm4_identity.c"), "-o", str(verifier)], check=True)
    checksum = hashlib.sha256(verifier.read_bytes()).hexdigest()
    registry = project / "stage6/known-variants.manifest"
    with registry.open("a") as stream:
        stream.write(f"/mnt/app/root/pcm4-projection/pcm4-verify|{checksum}\n")
    for variant in ("stage6", "stage7"):
        full = project / variant / "full"
        shutil.copy2(verifier, full / "pcm4-verify")
        manifest = full / "manifest"
        rows = [line.split("|") for line in manifest.read_text().splitlines()]
        for row in rows:
            if row[0] == "pcm4-verify":
                row[3] = checksum
        manifest.write_text("".join("|".join(row) + "\n" for row in rows))

    environment = dict(os.environ, PCM4_WIRELESS_ROOT_PREFIX=str(unit),
                       PCM4_STAGE6_TEST="1", PCM4_STAGE6_ROOT=str(unit))
    manage = sd / "pcm4-wireless/manage.sh"
    wired = project / "stage6/action.sh"
    jar = lsd / "jars/pcm4-cluster-addon.jar"
    state = run / "pcm4-wireless"

    def action(script, name, error=None):
        result = subprocess.run(["sh", str(script), name], env=environment,
                                text=True, capture_output=True, timeout=25)
        if error:
            assert result.returncode and error in result.stdout + result.stderr, result
        else:
            assert result.returncode == 0, result
        return result.stdout

    def check_backup():
        message = action(manage, "backup")
        backup = sd / message.strip().splitlines()[-1].split("backup. ")[1]
        for entry, source in (
            ("wired/dio_manager.original", stock / "dio_manager"),
            ("wired/lsd.sh.original", originals[lsd / "lsd.sh"]),
            ("wireless/btstack", stock / "btstack"),
            ("wireless/smartphone_integrator", stock / "smartphone_integrator"),
        ):
            assert (backup / entry).read_bytes() == source.read_bytes()
        assert (backup / "wired/recovery.sha256").is_file()

    check_backup()
    action(wired, "stage7-install-all")
    jar.write_bytes(old_jar.read_bytes())
    action(wired, "stage7-install-all")
    assert jar.read_bytes() == (project / "stage7/full/pcm4-cluster-addon.jar").read_bytes()
    check_backup()
    action(manage, "test")
    check_backup()
    action(wired, "stage6-install-all", "Reset wireless and restart PCM")
    action(wired, "stage7-revert-stock", "Reset wireless and restart PCM")
    state.mkdir()
    (state / "active").touch()
    action(manage, "reset")
    action(wired, "stage7-revert-stock", "Reset wireless and restart PCM")
    shutil.rmtree(state)
    action(wired, "stage7-revert-stock")
    assert not jar.exists()
    assert all(target.read_bytes() == source.read_bytes() for target, source in originals.items())
    assert not (run / ".pcm4-wireless-install").exists()
    print("PASS: stock, installed and staged backups, upgrade, interlock, wireless reset, and exact stock restore")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("card", "firmware", "stock", "old_jar"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--menu", default="PCM4_CN_CarPlay")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="pcm4-cn-combined-") as temporary:
        exercise(args.card, args.firmware, args.stock, args.old_jar, Path(temporary), args.menu)
