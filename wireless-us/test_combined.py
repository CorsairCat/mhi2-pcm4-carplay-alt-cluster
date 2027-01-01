#!/usr/bin/env python3
"""Check the full card's backup and wired/wireless sequencing on a host."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile
from zipfile import ZipFile


def prepare(card, firmware, stock, work, menu_name, sd=None, unit=None):
    """Unpack the card to sd and a stock unit model under unit (once)."""
    sd = sd or work / "sd"
    unit = unit or work / "unit"
    with ZipFile(card) as archive:
        archive.extractall(sd)
        menu = archive.read("esd/Launcher-sda0.esd").split(f"screen {menu_name} main\r\n".encode(), 1)[1]
        for label in (
            "Back up CarPlay recovery files", "Install or upgrade CarPlay (wired + wireless)",
            "Install Alt Screen only (wired CarPlay)", "Restore stock", "Installed version and next step",
            "Last action result", "Collect logs", "Restore factory firewall", "Verify SD1 writes",
        ):
            assert menu.count(f'label "{label}"'.encode()) == 1, label
        # v0.6.1: only the project trees, the two READMEs and the GEM shell.
        for name in archive.namelist():
            assert name.startswith(("pcm4ac-kit/", "pcm4-tests/", "pcm4-wireless/", "pcm4-select/", "esd/scripts/pcm4-")) or \
                name in ("README.md", "README-INSTALL.md", "SHA256SUMS", "esd/Launcher-sda0.esd", "pcm4-log.txt"), name
    new = (sd / "pcm4ac-kit").is_dir()   # 0.7.0 names; an older card has pcm4-tests/stage6, stage7
    project = sd / ("pcm4ac-kit" if new else "pcm4-tests")
    apps = unit / "mnt/app/eso/bin/apps"
    lsd = unit / "mnt/app/eso/hmi/lsd"
    lib = unit / "mnt/app/eso/lib"
    run = unit / "ramdisk/var/run"
    fresh = not apps.exists()
    for directory in (apps, lsd / "jars", lib, run, unit / "tmp", unit / "mnt/app/root"):
        directory.mkdir(parents=True, exist_ok=True)
    wireless = sd / "pcm4-wireless"
    saved_profiles = wireless / "saved-pf/stock"
    if saved_profiles.is_dir() and fresh:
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
    # 0.8.0: the stock uaputl (firmware fixtures lack it; given per profile).
    stock_uaputl = os.environ.get("PCM4_TEST_STOCK_UAPUTL")
    if stock_uaputl:
        originals[unit / "mnt/app/armle/sbin/uaputl"] = Path(stock_uaputl)
    if fresh:
        for target, source in originals.items():
            target.parent.mkdir(parents=True, exist_ok=True)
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
    registry = project / ("wired" if new else "stage6") / "known-variants.manifest"
    with registry.open("a") as stream:
        stream.write(f"/mnt/app/root/pcm4-projection/pcm4-verify|{checksum}\n")
    for variant in ("wired",) if new else ("stage6", "stage7"):
        full = project / variant / "full"
        shutil.copy2(verifier, full / "pcm4-verify")
        manifest = full / "manifest"
        rows = [line.split("|") for line in manifest.read_text().splitlines()]
        for row in rows:
            if row[0] == "pcm4-verify":
                row[3] = checksum
        manifest.write_text("".join("|".join(row) + "\n" for row in rows))

    environment = dict(os.environ, PCM4_WIRELESS_ROOT_PREFIX=str(unit),
                       PCM4_WIRED_TEST="1", PCM4_WIRED_ROOT=str(unit),
                       PCM4_STAGE6_TEST="1", PCM4_STAGE6_ROOT=str(unit))   # cards before 0.7.0
    return sd, unit, originals, environment


def exercise(card, firmware, stock, old_jar, work, menu_name):
    sd, unit, originals, environment = prepare(card, firmware, stock, work, menu_name)
    project = sd / "pcm4ac-kit"
    lsd = unit / "mnt/app/eso/hmi/lsd"
    run = unit / "ramdisk/var/run"
    manage = sd / "pcm4-wireless/manage.sh"
    wired = project / "wired/action.sh"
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
    action(wired, "wired-install")
    jar.write_bytes(old_jar.read_bytes())
    action(wired, "wired-install")
    assert jar.read_bytes() == (project / "wired/full/pcm4-cluster-addon.jar").read_bytes()
    check_backup()
    action(manage, "test")
    check_backup()
    action(wired, "wired-install", "Reset wireless and restart PCM")
    action(wired, "wired-restore", "Reset wireless and restart PCM")
    state.mkdir()
    (state / "active").touch()
    action(manage, "reset")
    action(wired, "wired-restore", "Reset wireless and restart PCM")
    shutil.rmtree(state)
    action(wired, "wired-restore")
    assert not jar.exists()
    assert all(target.read_bytes() == source.read_bytes() for target, source in originals.items())
    assert not (run / ".pcm4-wireless-install").exists()
    one_press(sd, unit, originals, jar, old_jar, environment)
    print("PASS: stock, installed and staged backups, upgrade, interlock, wireless reset, and exact stock restore;"
          " one-press install, confirm, upgrade, Alt Screen only and restore")


def one_press(sd, unit, originals, jar, old_jar, environment):
    """v0.6.1 carplay.sh: every GEM one-press path on the host model."""
    card = sd / "pcm4-wireless"
    carplay = card / "carplay.sh"
    apps = unit / "mnt/app/eso/bin/apps"
    root = unit / "mnt/app/root/pcm4-wireless"
    state = unit / "mnt/persist/pcm4-wireless"
    ram = unit / "ramdisk/var/run/pcm4-wireless"
    record = unit / "mnt/persist/pcm4-carplay/installed"
    note = unit / "mnt/app/root/pcm4ac-INSTALLED.txt"
    etc = unit / "mnt/system/etc"
    added = sd / "pcm4ac-kit/wired/full/pcm4-cluster-addon.jar"
    stock_profiles = {path.name: path.read_bytes() for path in (card / "saved-pf/stock").iterdir()}

    def press(name, expect=(), error=None):
        result = subprocess.run(["sh", str(carplay), name], env=environment,
                                text=True, capture_output=True, timeout=60)
        output = result.stdout + result.stderr
        if error:
            assert result.returncode and error in output, (name, output)
        else:
            assert result.returncode == 0, (name, output)
        for text in expect:
            assert text in output, (name, text, output)
        return output

    def services(kind):
        for name in ("btstack", "smartphone_integrator"):
            source = root / kind / name if kind else originals[apps / name]
            assert (apps / name).read_bytes() == source.read_bytes(), (name, kind)

    def runtime():
        """A wireless runtime that stops when manage.sh asks (resetting)."""
        ram.mkdir(parents=True, exist_ok=True)
        (ram / "active").touch()
        (ram / "runtime.pid").write_text("1\n")
        return subprocess.Popen(["sh", "-c", f'n=0; while [ ! -f "{state}/resetting" ] && [ "$n" -lt 300 ]; do '
                                             f'sleep .1; n=$((n + 1)); done; rm -f "{ram}/runtime.pid"'],
                                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def reboot():
        shutil.rmtree(ram, ignore_errors=True)

    def sd_backups():
        folder = sd / "pcm4ac-kit/backups"
        return sorted(p for p in folder.iterdir() if not p.name.startswith(".")) if folder.is_dir() else []

    def new_backup(before):
        """0.6.17: Install or upgrade leaves one verified stock copy on the card."""
        added_now = [p for p in sd_backups() if p not in before and p.name.startswith("carplay-")]
        assert len(added_now) == 1, added_now
        for name in ("btstack", "smartphone_integrator"):
            assert (added_now[0] / "wireless" / name).read_bytes() == originals[apps / name].read_bytes(), name
        assert (added_now[0] / "wired/recovery.sha256").is_file()

    press("status", ("Wireless CarPlay: not installed.", "Wired CarPlay files: stock."))
    before = sd_backups()
    press("install", ("STEP 1 OF 2 DONE", "Copying the stock recovery files to the SD card", "Verified CarPlay recovery backup."))
    new_backup(before)
    assert (state / "trial.pending").is_file() and jar.read_bytes() == added.read_bytes()
    text = note.read_text()
    assert str(unit) not in text, text
    uaputl = unit / "mnt/app/armle/sbin/uaputl"
    if uaputl in originals:
        stock_bytes = originals[uaputl].read_bytes()
        build = hashlib.sha256(stock_bytes).hexdigest()[:8]
        assert uaputl.read_bytes() == (sd / f"pcm4-wireless/uaputl/{build}/uaputl").read_bytes(), "uaputl not patched"
        assert (unit / "mnt/app/root/pcm4-wireless/wired/uaputl").read_bytes() == stock_bytes, "stock uaputl not kept"
        assert "replaced /mnt/app/armle/sbin/uaputl" in text, text
        print(f"uaputl {build}: patched build installed with the trial, stock kept in wired/:ok")
    for line in ("project=pcm4ac", "package=trial", "[wireless]", "added /mnt/app/root/pcm4-wireless/",
                 "replaced /mnt/app/eso/bin/apps/btstack", "added /mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar",
                 "added /mnt/system/etc/pcm4-carplay-pf.conf", "replaced /mnt/system/etc/pf.conf",
                 "[each boot, RAM only]", "linked /eso/telephone/start-ap.sh"):
        assert line in text, (line, text)
    services("dispatch")
    assert "package=trial" in record.read_text()
    press("install", ("STEP 1 IS ALREADY DONE",))
    # The trial boot without a wireless session: nothing is confirmed.
    (state / "trial.pending").replace(state / "trial.consumed")
    ram.mkdir(parents=True)
    (ram / "active").touch()
    output = press("install", error="Not confirmed yet")
    assert "the CarPlay service is not ready yet" in output, output
    assert not (state / "enabled").exists()
    # 0.7.6: a verified wireless session confirms the trial with no live
    # firewall readback (filter.applied absent, as on MU0816 with no
    # /tmp/dhcp.opts). Relative bind: the socket path limit is 104-108 bytes.
    (unit / "tmp").mkdir(exist_ok=True)
    assert not (ram / "filter.applied").exists()
    here = os.getcwd()
    live = subprocess.Popen(["sleep", "60"])
    try:
        with socket.socket(socket.AF_UNIX) as listener:
            os.chdir(unit / "tmp")
            try:
                listener.bind("carplay_si_control.sock")
            finally:
                os.chdir(here)
            (ram / "runtime.pid").write_text(f"{live.pid}\n")
            press("install", error="complete a session before installing")
            if (card / "pcm4ac-media-receipt").is_file():
                (ram / "session.media").write_text(f"{live.pid} {live.pid} 2 3 4 {live.pid}\n")
            else:
                (ram / "session.verified").write_text("1\n")
            press("install", ("live readback not available on this boot",
                              "Wireless CarPlay enabled for future boots.", f"DONE: CarPlay v"))
        assert (state / "enabled").is_file()
    finally:
        live.terminate()
        live.wait()
        (unit / "tmp/carplay_si_control.sock").unlink(missing_ok=True)
    (state / "pairing").mkdir(exist_ok=True)
    (state / "pairing/phone").write_text("kept")
    reboot()
    press("install", ("is already installed. Nothing changed.",))
    press("status", ("Wireless CarPlay: installed, this card's build.",))

    # A newer card: another wireless build and changed firewall rules.
    def rewrite(manifest, name, data):
        (card / name).write_bytes(data)
        rows = [line.split("  ", 1) for line in (card / manifest).read_text().splitlines()]
        (card / manifest).write_text("".join(
            f"{hashlib.sha256(data).hexdigest() if row[1] == name.split('/', 1)[-1] or row[1] == name else row[0]}"
            f"  {row[1]}\n" for row in rows))
    conf = (card / "region.conf").read_text().replace("version=", "version=9.")
    rewrite("payload.sha256", "region.conf", conf.encode())
    rules = (card / "pcm4ac-firewall.rules").read_bytes() + b"# newer rules\n"
    rewrite("payload.sha256", "pcm4ac-firewall.rules", rules)
    rewrite("saved-pf.sha256", "saved-pf/pcm4-carplay-pf.conf", rules)
    rewrite("payload.sha256", "saved-pf/pcm4-carplay-pf.conf", rules)
    jar.write_bytes(old_jar.read_bytes())
    process = runtime()
    before = sd_backups()
    output = press("install", ("Upgrading wireless CarPlay", "DONE: CarPlay v9.", "stays enabled and paired",
                               "Verified CarPlay recovery backup."))
    process.wait(timeout=5)
    new_backup(before)
    assert "STEP" not in output
    assert (root / "region.conf").read_text() == conf and (root / "pcm4ac-firewall.rules").read_bytes() == rules
    assert (etc / "pcm4-carplay-pf.conf").read_bytes() == rules
    assert (state / "enabled").is_file() and (state / "pairing/phone").read_text() == "kept"
    assert not (state / "resetting").exists() and not (root.parent / "pcm4-wireless.old").exists()
    assert not (root.parent / "pcm4-wireless.new").exists()
    services("dispatch")
    assert jar.read_bytes() == added.read_bytes()
    assert "version=9." in record.read_text() and "package=full" in record.read_text()
    reboot()

    # Only the wired files drifted: wireless pauses for the wired step.
    jar.write_bytes(old_jar.read_bytes())
    process = runtime()
    press("install", ("Wireless stopped for the rest of this boot.", "DONE: CarPlay v9."))
    process.wait(timeout=5)
    assert jar.read_bytes() == added.read_bytes() and (state / "enabled").is_file()
    assert not (state / "resetting").exists()
    reboot()

    # An upgrade cut between its two renames: the installed build comes back.
    root.replace(root.parent / "pcm4-wireless.old")
    press("install", ("Recovered the wireless build of an interrupted upgrade.",
                      "This wireless build is already installed."))
    assert root.is_dir() and not (root.parent / "pcm4-wireless.old").exists()

    # A record that no longer holds: nothing changes.
    (root / "boot.sh").write_text("#!/bin/sh\n")
    rewrite("payload.sha256", "region.conf", (card / "region.conf").read_bytes() + b"#\n")
    press("install", error="differ from their record")
    services("dispatch")
    (root / "boot.sh").write_bytes((card / "boot.sh").read_bytes())

    press("alt-only", ("Removing wireless CarPlay", "already installed", "DONE: wired CarPlay"))
    assert not root.exists() and not state.exists() and "package=alt-screen" in record.read_text()
    assert "package=alt-screen" in note.read_text() and "[wireless]" not in note.read_text()
    services(None)
    assert {name: (etc / name).read_bytes() for name in stock_profiles} == stock_profiles
    assert not (etc / "pcm4-carplay-pf.conf").exists()

    ram.mkdir(parents=True)
    (ram / "active").touch()
    press("install", error="Restart PCM, then select Install or upgrade again")
    reboot()
    press("install", ("STEP 1 OF 2 DONE",))
    press("restore", ("DONE: CarPlay files are back to stock.",))
    assert not jar.exists() and not root.exists() and not state.exists() and not record.parent.exists()
    assert not note.exists() and not note.with_name(note.name + ".new").exists()
    assert all(target.read_bytes() == source.read_bytes() for target, source in originals.items())
    assert {name: (etc / name).read_bytes() for name in stock_profiles} == stock_profiles
    press("restore", ("already stock",))
    press("status", ("Wireless CarPlay: not installed.", "Wired CarPlay files: stock."))

    # 0.8.5-rc2: no in-place upgrade from before 0.7.7; Restore stock still works.
    press("install", ("STEP 1 OF 2 DONE",))
    conf = root / "region.conf"
    current = conf.read_text()
    for old, shown in (("0.7.6", "v0.7.6"), ("0.6.15-alpha", "v0.6.15-alpha"), ("", "an unknown build")):
        conf.write_text(current.replace(f"version={version_of(current)}", f"version={old}"))
        before = {path: path.read_bytes() for path in (conf, record, jar)}
        for name in ("install", "alt-only"):
            out = press(name, (f"Installed: CarPlay {shown}.", "before 0.7.7"), error="Restore stock first")
            assert "Upgrading wireless" not in out and "Removing wireless" not in out, out
        assert {path: path.read_bytes() for path in before} == before
        press("status", ("Next: Restore stock, restart PCM",))
    for new in ("0.7.7", "0.7.10", "0.8.0-rc1", "1.0.0"):
        conf.write_text(current.replace(f"version={version_of(current)}", f"version={new}"))
        assert "before 0.7.7" not in press("install"), new
    conf.write_text(current)
    press("restore", ("DONE: CarPlay files are back to stock.",))
    assert all(target.read_bytes() == source.read_bytes() for target, source in originals.items())
    # Wired only, from a card without an install record (before 0.6.1).
    press("alt-only", ("DONE: wired CarPlay",))
    record.unlink()
    jar.write_bytes(old_jar.read_bytes())
    press("install", ("Installed: CarPlay an unknown build.",), error="Restore stock first")
    assert jar.read_bytes() == old_jar.read_bytes() and not root.exists()
    press("restore", ("DONE: CarPlay files are back to stock.",))
    assert all(target.read_bytes() == source.read_bytes() for target, source in originals.items())


def version_of(conf_text):
    for line in conf_text.splitlines():
        if line.startswith("version="):
            return line.split("=", 1)[1]
    raise AssertionError("no version= in region.conf")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("card", "firmware", "stock", "old_jar"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--menu", default="PCM4_CarPlay")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="pcm4ac-combined-") as temporary:
        exercise(args.card, args.firmware, args.stock, args.old_jar, Path(temporary), args.menu)
