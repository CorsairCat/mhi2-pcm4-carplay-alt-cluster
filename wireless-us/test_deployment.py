#!/usr/bin/env python3
"""Exercise the actual SD scripts on a disposable filesystem using stock firmware inputs."""
import argparse
import os
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile
from zipfile import ZipFile


def exercise(archive, stock, dio_bytes, base):
    card = base / "card"
    unit = base / "unit"
    with ZipFile(archive) as bundle:
        bundle.extractall(card)
        menu = bundle.read("esd/Launcher-sda0.esd")
        for label in (b"Test Wireless CarPlay", b"Install Wireless CarPlay", b"Reset to Working Wired CarPlay"):
            assert menu.count(label) == 1
    card /= "pcm4-wireless"
    app = unit / "mnt/app"
    apps = app / "eso/bin/apps"
    apps.mkdir(parents=True)
    (app / "root").mkdir()
    lib = app / "eso/lib"
    lib.mkdir()
    state = unit / "mnt/persist/pcm4-wireless"
    state.parent.mkdir(parents=True)
    run = unit / "ramdisk/var/run"
    run.mkdir(parents=True)
    sock_path = unit / "tmp/carplay_si_control.sock"
    sock_path.parent.mkdir()
    files = {name: (stock / name).read_bytes() for name in ("btstack", "smartphone_integrator")}
    for name, data in files.items():
        (apps / name).write_bytes(data)
        (apps / name).chmod(0o755)
    dio = apps / "dio_manager"
    dio.write_bytes(dio_bytes)
    shutil.copyfile(stock / "libairplay.so", lib / "libairplay.so")
    env = dict(os.environ, PCM4_WIRELESS_ROOT_PREFIX=str(unit))
    root = app / "root/pcm4-wireless"

    def action(name, expect=0):
        result = subprocess.run(["sh", str(card / "manage.sh"), name], env=env, capture_output=True, text=True)
        assert result.returncode == expect, (result.args, result.returncode, result.stdout, result.stderr)

    def boot(expected):
        result = subprocess.run(["sh", str(root / "boot.sh"), "btstack", "boot-test"],
                                env=env, capture_output=True, text=True)
        assert result.returncode == 0 and result.stdout.strip() == expected, (result.stdout, result.stderr)

    def stub(path, label):
        original = path.read_bytes()
        path.write_text(f'#!/bin/sh\nprintf "%s\\n" "{label}: $1"\n')
        path.chmod(0o755)
        return original

    action("install", 1)
    action("test")
    assert (state / "trial.pending").is_file()
    action("install", 1)
    cand = root / "wireless/btstack"
    wired_copy = root / "wired/btstack"
    candidate_bytes = stub(cand, "wireless")
    wired_bytes = stub(wired_copy, "wired")
    boot("wireless: boot-test")
    boot("wireless: boot-test")
    assert (state / "trial.consumed").is_file() and not (state / "trial.pending").exists()
    shutil.rmtree(run / "pcm4-wireless")
    boot("wired: boot-test")
    cand.write_bytes(candidate_bytes)
    wired_copy.write_bytes(wired_bytes)

    action("test")
    shutil.rmtree(run / "pcm4-wireless")
    candidate_bytes = stub(cand, "wireless")
    boot("wireless: boot-test")
    cand.write_bytes(candidate_bytes)
    (run / "pcm4-wireless/filter.applied").touch()
    with socket.socket(socket.AF_UNIX) as listener:
        listener.bind(str(sock_path))
        action("install")
    assert (state / "enabled").is_file()
    shutil.rmtree(run / "pcm4-wireless")
    candidate_bytes = stub(cand, "wireless")
    boot("wireless: boot-test")
    cand.write_bytes(candidate_bytes)

    (apps / "btstack").write_bytes(b"unrecognized later service configuration")
    action("reset", 1)
    assert (apps / "btstack").read_bytes() == b"unrecognized later service configuration"
    shutil.copyfile(root / "dispatch/btstack", apps / "btstack")
    cand.write_bytes(b"damaged wireless candidate")
    action("reset")
    action("reset")
    assert not (root.exists() or state.exists())
    assert all((apps / name).read_bytes() == data for name, data in files.items())
    assert dio.read_bytes() == dio_bytes

    dio.write_bytes(dio_bytes[:-1] + bytes([dio_bytes[-1] ^ 1]))
    action("test", 1)
    assert not root.exists()
    dio.write_bytes(dio_bytes)
    (apps / "btstack").write_bytes(b"different firmware")
    action("test", 1)
    assert not root.exists()
    (apps / "btstack").write_bytes(files["btstack"])
    (card / "wireless/btstack").write_bytes(b"damaged SD payload")
    action("test", 1)
    assert not root.exists()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("stock", type=Path)
    parser.add_argument("wired", type=Path)
    args = parser.parse_args()
    with ZipFile(args.wired) as bundle:
        name = next(name for name in bundle.namelist() if name.endswith("/stage7/full/dio_manager"))
        wired_dio = bundle.read(name)
    for label, dio in (("stock", (args.stock / "dio_manager").read_bytes()), ("alt-screen", wired_dio)):
        with tempfile.TemporaryDirectory(prefix="pcm4-wtest-", dir="/tmp") as root:
            exercise(args.archive, args.stock, dio, Path(root))
        print(f"PASS ({label}): trial, promotion, exact reset, unknown DIO and corrupt SD rejection")
