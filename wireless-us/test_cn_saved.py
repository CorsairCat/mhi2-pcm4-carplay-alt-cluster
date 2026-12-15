#!/usr/bin/env python3
"""Exercise switching CN firewall strategies and recovering exact factory bytes."""
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
from zipfile import ZipFile

from package_cn_saved import PROFILES
from test_cn_firewall import PROFILE


HOOK = 'anchor "PCM4WirelessCarPlay" in on uap0 inet from (uap0:network) to any\n'
FENCE = "block drop in quick on uap0 from any to (uap0)\n"
PF = """#!/bin/sh
case "$*" in
    '-n -R -f '*) [ ! -f "$MODEL/reject" ] ;;
    '-sr') cat "$MODEL/root" ;;
    '-a PCM4WirelessCarPlay -sr') cat "$MODEL/anchor" ;;
    *) touch "$MODEL/unexpected-write"; exit 99 ;;
esac
"""


def exercise(runtime_archive, saved_archive, stock, work):
    def extract(zip_path, label):
        with ZipFile(zip_path) as archive:
            archive.extractall(work / label)
        return work / label / "pcm4-wireless"

    runtime = extract(runtime_archive, "runtime")
    saved = extract(saved_archive, "saved")
    unit = work / "pcm"
    app = unit / "mnt/app"
    apps = app / "eso/bin/apps"
    lib = app / "eso/lib"
    etc = unit / "mnt/system/etc"
    root = app / "root/pcm4-wireless"
    state = unit / "mnt/persist/pcm4-wireless"
    backup = state.parent / "pcm4-cn-pf-originals"
    ram = unit / "ramdisk/var/run/pcm4-wireless"
    pfctl = app / "armle/sbin/pfctl"
    model = work / "model"
    for path in (apps, lib, etc, root.parent, ram.parent, pfctl.parent, model, unit / "tmp"):
        path.mkdir(parents=True)
    pfctl.write_text(PF)
    pfctl.chmod(0o755)
    for name in ("btstack", "smartphone_integrator", "dio_manager"):
        shutil.copyfile(stock / name, apps / name)
    shutil.copyfile(stock / "libairplay.so", lib / "libairplay.so")

    factory = {}
    changed = {}
    for name in PROFILES:
        factory[name] = (saved / "saved-pf/stock" / name).read_bytes()
        changed[name] = (saved / "saved-pf/modified" / name).read_bytes()
        (etc / name).write_bytes(factory[name])
    rules = etc / "pcm4-carplay-pf.conf"
    env = dict(os.environ, PCM4_WIRELESS_ROOT_PREFIX=str(unit), MODEL=str(model))

    def invoke(script, action, failure=None):
        result = subprocess.run(["sh", str(script), action], env=env,
                                capture_output=True, text=True, timeout=24)
        output = result.stdout + result.stderr
        if failure:
            assert result.returncode and failure in output, result
        else:
            assert result.returncode == 0, result
        return output

    def manage(card, action, failure=None):
        return invoke(card / "manage.sh", action, failure)

    def assert_profiles(expected):
        assert {name: (etc / name).read_bytes() for name in PROFILES} == expected

    manage(runtime, "test")
    assert_profiles(factory)
    manage(saved, "test", "A different candidate is staged")
    manage(runtime, "reset")

    (etc / "pf.ecm0.conf").write_bytes(b"foreign profile")
    manage(saved, "test", "differs from both known")
    assert not root.exists() and not rules.exists()
    (etc / "pf.ecm0.conf").write_bytes(factory["pf.ecm0.conf"])
    (model / "reject").touch()
    manage(saved, "test", "QNX PF rejected the saved anchor syntax")
    assert_profiles(factory)
    assert not (state / "trial.pending").exists() and not rules.exists()
    (model / "reject").unlink()

    manage(saved, "test")
    manage(saved, "test")
    assert_profiles(changed)
    assert rules.read_bytes() == (saved / "cn-firewall.rules").read_bytes()
    assert {name: (backup / name).read_bytes() for name in PROFILES} == factory
    manage(runtime, "reset", "saved-firewall card to Reset")

    # Model the readback after PCM has loaded one of its saved profiles.
    (model / "root").write_text(PROFILE.replace(FENCE, HOOK + FENCE))
    (model / "anchor").write_bytes(rules.read_bytes())
    (root / "wireless/btstack").write_text("#!/bin/sh\necho saved-candidate\n")
    assert "saved-candidate" in invoke(root / "boot.sh", "btstack")
    shutil.copyfile(saved / "wireless/btstack", root / "wireless/btstack")
    firewall = root / "cn-firewall.sh"
    invoke(firewall, "open")
    (model / "root").write_text((model / "root").read_text() + "block in quick on ecm0 all\n")
    invoke(firewall, "check")
    (model / "anchor").write_text("")
    invoke(firewall, "check", "changed during the trial")
    (model / "anchor").write_bytes(rules.read_bytes())

    with socket.socket(socket.AF_UNIX) as listener:
        listener.bind(str(unit / "tmp/carplay_si_control.sock"))
        with subprocess.Popen(["sleep", "30"]) as process:
            try:
                (ram / "runtime.pid").write_text(f"{process.pid}\n")
                manage(saved, "install", "complete a session")
                (ram / "session.verified").write_text("1\n")
                manage(saved, "install")
                assert (state / "enabled").is_file()
            finally:
                process.terminate()
                (ram / "runtime.pid").unlink()

    # Reconstruct a partial update and a lost PCM backup. The SD recovery
    # copies still restore every original and allow an ordinary wired reset.
    (etc / "pf.ppp0.conf").write_bytes(factory["pf.ppp0.conf"])
    (backup / "pf.conf").unlink()
    (saved / "wireless/btstack").write_bytes(b"damaged unrelated payload")
    manage(saved, "firewall-restore")
    assert_profiles(factory)
    assert not rules.exists() and not (model / "unexpected-write").exists()
    manage(saved, "reset")
    assert not root.exists() and not state.exists()
    for name in ("btstack", "smartphone_integrator"):
        assert (apps / name).read_bytes() == (stock / name).read_bytes()
    print("PASS: CN strategy switch, refusal, saved boot, session promotion, partial recovery, and exact reset")


if __name__ == "__main__":
    # Keep the Unix socket path short on macOS.
    with tempfile.TemporaryDirectory(prefix="pcpf-", dir="/tmp") as directory:
        exercise(*(Path(path) for path in sys.argv[1:]), Path(directory))
