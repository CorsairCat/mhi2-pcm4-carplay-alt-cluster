#!/usr/bin/env python3
"""Exercise switching regional firewall strategies and recovering exact factory bytes."""
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from zipfile import ZipFile

# A stock CN uap0 firewall root (the live-PF model) and the four profiles the
# saved mode replaces (from the retired test_cn_firewall / package_saved).
PROFILE = """scrub in all
block drop in quick on uap0 from <blacklist> to any
block drop in quick on uap0 inet from ! (uap0:network) to any
block drop in quick on uap0 from any to (uap0)
anchor "wlan_data" in on uap0 from (uap0:network) to any
"""
PROFILES = ("pf.conf", "pf.mlan0.conf", "pf.ppp0.conf", "pf.ecm0.conf")


HOOK = 'anchor "PCM4WirelessCarPlay" in on uap0 inet from (uap0:network) to any\n'
FENCE = "block drop in quick on uap0 from any to (uap0)\n"
PF = """#!/bin/sh
case "$*" in
    '-n -R -f '*) [ ! -f "$MODEL/reject" ] ;;
    '-sr')
        if [ -f "$MODEL/fail-root" ]; then exit 1; fi
        if [ -f "$MODEL/slow-root" ]; then
            : > "$MODEL/root-reading"
            sleep 2.1
        fi
        cat "$MODEL/root"
        if [ -f "$MODEL/startup-root" ]; then
            mv "$MODEL/startup-root" "$MODEL/root"
        fi
        ;;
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
    assert rules.read_bytes() == (saved / "pcm4ac-firewall.rules").read_bytes()
    assert {name: (backup / name).read_bytes() for name in PROFILES} == factory
    manage(runtime, "reset", "saved-firewall card to Reset")

    # The saved-root readback can be empty until PCM loads its profiles.
    (model / "root").write_text("")
    (model / "startup-root").write_text(PROFILE.replace(FENCE, HOOK + FENCE))
    (model / "anchor").write_bytes(rules.read_bytes())
    (root / "wireless/btstack").write_text("#!/bin/sh\necho saved-candidate\n")
    (root / "si_startup").write_text("#!/bin/sh\necho saved-si\n")
    (root / "runtime.sh").write_text("#!/bin/sh\nexit 0\n")
    identity = (root / "identity.manifest").read_bytes() if (root / "identity.manifest").exists() else None
    if identity is not None:
        # boot.sh's firmware identity gate (test_universal_card.py tests it):
        # this fixture has the services, dio_manager, libairplay and PF profiles.
        rows = [line for line in (root / "identity.manifest").read_text().splitlines()
                if line.startswith("opt ") or line.split(" ")[1:2] and (unit / line.split(" ")[1].lstrip("/")).is_file()
                or line.startswith("#")]
        assert any(" /mnt/app/eso/lib/libairplay.so " in line for line in rows)
        (root / "identity.manifest").write_text("\n".join(rows) + "\n")
    if (root / "pcm4ac-native-pf-order").exists():
        assert "saved-candidate" in invoke(root / "boot.sh", "btstack")
        assert "saved-si" in invoke(root / "boot.sh", "smartphone_integrator")
        assert not list(ram.glob("filter.boot.*"))
        assert (model / "startup-root").is_file(), "boot touched the PF loader stub"
        (model / "startup-root").replace(model / "root")
        (unit / "tmp/dhcp.opts").touch()
    else:
        (model / "slow-root").touch()
        # A valid retry takes longer than the old five-second peer deadline.
        with subprocess.Popen(["sh", str(root / "boot.sh"), "btstack"], env=env,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) as first:
            deadline = time.monotonic() + 3
            while not (model / "root-reading").exists():
                assert first.poll() is None and time.monotonic() < deadline, "PF read did not start"
                time.sleep(0.01)
            assert "saved-si" in invoke(root / "boot.sh", "smartphone_integrator")
            stdout, stderr = first.communicate(timeout=15)
            assert first.returncode == 0 and "saved-candidate" in stdout, (stdout, stderr)
        assert "Retrying readback" in (ram / "runtime.log").read_text()
        (model / "slow-root").unlink()
    for name in ("wireless/btstack", "si_startup", "runtime.sh"):
        shutil.copyfile(saved / name, root / name)
    if identity is not None:
        (root / "identity.manifest").write_bytes(identity)
    firewall = root / "pcm4ac-firewall.sh"
    receipt = ram / "filter.applied"
    (model / "fail-root").touch()
    assert "WARNING: Live PF readback unavailable" in invoke(firewall, "open")
    assert not receipt.exists()
    (model / "fail-root").unlink()
    invoke(firewall, "check")
    assert receipt.read_bytes() == rules.read_bytes()

    invoke(firewall, "open")
    (model / "root").write_text((model / "root").read_text() + "block in quick on ecm0 all\n")
    invoke(firewall, "check")
    (model / "anchor").write_text("")
    assert "WARNING: Live PF readback unavailable" in invoke(firewall, "check")
    assert "WARNING" not in invoke(firewall, "check")
    invoke(saved / "promotion-check.sh", "check", "PF anchor readback is empty")
    assert receipt.read_bytes() == rules.read_bytes()
    (model / "anchor").write_text("block drop all\n")
    invoke(firewall, "check", "changed during the trial")
    (model / "anchor").write_bytes(rules.read_bytes())

    with socket.socket(socket.AF_UNIX) as listener:
        listener.bind(str(unit / "tmp/carplay_si_control.sock"))
        with subprocess.Popen(["sleep", "30"]) as process:
            try:
                (ram / "runtime.pid").write_text(f"{process.pid}\n")
                manage(saved, "install", "complete a session")
                (ram / "session.verified").write_text("1\n")
                if (saved / "pcm4ac-media-receipt").is_file():
                    media = ram / "session.media"
                    pid = process.pid
                    manage(saved, "install", "complete a session")
                    media.write_text(f"{pid} 1 2 3 4 {pid}\n")
                    manage(saved, "install", "complete a session")
                    media.write_text(f"{pid} {pid} 2 3 4 1\n")
                    manage(saved, "install", "complete a session")
                    media.write_text(f"1 {pid} 2 3 4 {pid}\n")
                    manage(saved, "install", "complete a session")
                    media.write_text(f"{pid} {pid} 2 3 4 {pid}\n")
                # 0.7.6: no live readback (MU0816 never writes /tmp/dhcp.opts)
                # does not block a verified session.
                applied = receipt.read_bytes()
                receipt.unlink()
                assert "live readback not available" in manage(saved, "install")
                assert (state / "enabled").is_file()
                receipt.write_bytes(applied)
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
    print("PASS: strategy switch, refusal, saved boot, session promotion, partial recovery, and exact reset")


if __name__ == "__main__":
    # Keep the Unix socket path short on macOS.
    with tempfile.TemporaryDirectory(prefix="pcpf-", dir="/tmp") as directory:
        exercise(*(Path(path) for path in sys.argv[1:]), Path(directory))
