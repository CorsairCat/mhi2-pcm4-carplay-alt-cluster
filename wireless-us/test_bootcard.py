#!/usr/bin/env python3
"""0.6.5/0.6.7 boot-time SD card check (pcm4-bootcard.sh) and boot.sh gating on a host.

  test_bootcard.py CARD FIRMWARE STOCK [OLDER_CARD]

Installs CARD as test_combined.py does (GEM Install or upgrade, trial then
enabled) and runs the INSTALLED pcm4-bootcard.sh with a host clock hook:
no card, cards that appear late (0.6.12: watched until 600 s), the log card (0.8.5-rc5: 17 snapshots to 2 h, privacy,
20-boot rotation, removal before 3 min, read-only and remounted cards), the
restore card (read-only, then restore from the installed files, then later
boots). Outside the restore, nothing under the unit's flash may change.
Then boot.sh's gating with stand-in services, and (0.6.7) the wired lsd.sh
start of the Alt Screen only copy: one instance with or without wireless,
and an Alt Screen only unit (no card, card without a request, log card,
restore card through the GEM Restore stock path from the installed copy).
"""
import hashlib
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from zipfile import ZipFile

MAC = "a4:b1:c2:d3:e4:f5"
# 0.8.5-rc5 snapshot schedule (pcm4-bootcard.sh log_times).
LOG_TIMES = [60, 180, 300, 600, 900, 1200, 1500, 1800] + list(range(2400, 7201, 600))
LAST = LOG_TIMES[-1]


def tree(path, skip=("ramdisk", "tmp", "fs")):
    result = {}
    for item in sorted(path.rglob("*")):
        rel = item.relative_to(path)
        if rel.parts[0] in skip:
            continue
        result[str(rel)] = hashlib.sha256(item.read_bytes()).hexdigest() if item.is_file() else "dir"
    return result


def setup(card, firmware, stock, work, upgrade_from=None, action="install", tamper=None):
    # With upgrade_from: install that older card first, then CARD over it.
    newer = card
    card = upgrade_from or card
    sd = work / "sd"
    unit = work / "unit"
    with ZipFile(card) as archive:
        archive.extractall(sd)
    wireless = sd / "pcm4-wireless"
    apps = unit / "mnt/app/eso/bin/apps"
    lsd = unit / "mnt/app/eso/hmi/lsd"
    lib = unit / "mnt/app/eso/lib"
    for directory in (apps, lsd / "jars", lib, unit / "ramdisk/var/run", unit / "tmp", unit / "mnt/app/root"):
        directory.mkdir(parents=True)
    if (wireless / "saved-pf/stock").is_dir():
        shutil.copytree(wireless / "saved-pf/stock", unit / "mnt/system/etc")
        parser = unit / "mnt/app/armle/sbin/pfctl"
        parser.parent.mkdir(parents=True)
        parser.write_text('#!/bin/sh\n[ "$#" = 4 ] && [ "$1" = -n ] && [ "$2" = -R ] && [ "$3" = -f ] && [ -s "$4" ]\n')
        parser.chmod(0o755)
    originals = {apps / n: stock / n for n in ("dio_manager", "btstack", "smartphone_integrator")}
    originals[lsd / "lsd.sh"] = firmware / "app50/files/eso/hmi/lsd/lsd.sh"
    originals[lib / "libairplay.so"] = stock / "libairplay.so"
    if os.environ.get("PCM4_TEST_STOCK_UAPUTL"):   # 0.8.0: replaced at install
        originals[unit / "mnt/app/armle/sbin/uaputl"] = Path(os.environ["PCM4_TEST_STOCK_UAPUTL"])
    if os.environ.get("PCM4_TEST_STOCK_CONNMAN"):  # 0.8.5-rc6: 40 MHz builds replaced at install
        originals[apps / "connectionmanager"] = Path(os.environ["PCM4_TEST_STOCK_CONNMAN"])
    for target, source in originals.items():
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
    for name, source in (("eso/lib/libairplay.so", stock / "libairplay.so"),
                         ("armle/lib/libnvss_video.so", firmware / "app50/files/armle/lib/libnvss_video.so"),
                         ("ifs/lsd.jxe", firmware / "mifs50/files/ifs/lsd.jxe")):
        (unit / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, unit / name)

    env = dict(os.environ, PCM4_WIRELESS_ROOT_PREFIX=str(unit), PCM4_WIRED_TEST="1", PCM4_WIRED_ROOT=str(unit),
               PCM4_STAGE6_TEST="1", PCM4_STAGE6_ROOT=str(unit))   # cards before 0.7.0
    if action == "alt-only":
        install(sd, env, "DONE: wired CarPlay, Alt Screen", action, tamper)
        return sd, unit, env, originals
    install(sd, env, "STEP 1 OF 2 DONE")
    state = unit / "mnt/persist/pcm4-wireless"
    (state / "trial.pending").replace(state / "enabled")
    if upgrade_from:
        # The newer card on a fresh SD: GEM Install or upgrade, one press.
        sd = work / "sd-new"
        with ZipFile(newer) as archive:
            archive.extractall(sd)
        install(sd, env, "Upgrading wireless CarPlay from v")
    return sd, unit, env, originals


def install(sd, env, expect, action="install", tamper=None):
    """Host verifier in place of the ARM one, in the card's wired tree and in
    its restore-kit copy (payload.sha256 follows); then Install or upgrade."""
    new = (sd / "pcm4ac-kit").is_dir()   # 0.7.0 names; an older card has pcm4-tests/stage6, stage7
    project = sd / ("pcm4ac-kit" if new else "pcm4-tests")
    scripts = "wired" if new else "stage6"
    wireless = sd / "pcm4-wireless"
    native = Path(__file__).resolve().parents[1] / "native"
    verifier = project / "integration/pcm4-verify"
    subprocess.run(["cc", str(native / "pcm4_verify.c"), str(native / "pcm4_identity.c"), "-o", str(verifier)],
                   check=True)
    checksum = hashlib.sha256(verifier.read_bytes()).hexdigest()
    with (project / scripts / "known-variants.manifest").open("a") as stream:
        stream.write(f"/mnt/app/root/pcm4-projection/pcm4-verify|{checksum}\n")
    for variant in ("wired",) if new else ("stage6", "stage7"):
        full = project / variant / "full"
        shutil.copy2(verifier, full / "pcm4-verify")
        rows = [line.split("|") for line in (full / "manifest").read_text().splitlines()]
        for row in rows:
            if row[0] == "pcm4-verify":
                row[3] = checksum
        (full / "manifest").write_text("".join("|".join(row) + "\n" for row in rows))
    kit = wireless / "restore-kit" / project.name
    for rel in ("integration/pcm4-verify", f"{scripts}/known-variants.manifest",
                "wired/full/manifest" if new else "stage7/full/manifest"):
        if kit.is_dir():
            shutil.copy2(project / rel, kit / rel)
    rows = []
    for line in (wireless / "payload.sha256").read_text().splitlines():
        digest, rel = line.split("  ", 1)
        rows.append(f"{hashlib.sha256((wireless / rel).read_bytes()).hexdigest()}  {rel}\n")
    (wireless / "payload.sha256").write_text("".join(rows))
    if tamper:
        tamper(wireless)
    result = subprocess.run(["sh", str(wireless / "carplay.sh"), action], env=env, text=True,
                            capture_output=True, timeout=120)
    assert result.returncode == 0 and expect in result.stdout, result
    root = env.get("PCM4_WIRELESS_ROOT_PREFIX")
    if root:
        Path(root, "tmp", "install-output.txt").write_text(result.stdout)
    print(f"{action}:", " / ".join(line for line in result.stdout.splitlines() if "v0." in line or "DONE" in line))


def main(card, firmware, stock, work, upgrade_from=None):
    sd, unit, env, originals = setup(card, firmware, stock, work, upgrade_from)
    root = unit / "mnt/app/root/pcm4-wireless"
    run = unit / "ramdisk/var/run"
    gate = run / "pcm4-bootcard"
    ram = run / "pcm4-wireless"
    slot = unit / "fs/sda0"
    script = root / "pcm4-bootcard.sh"
    assert script.is_file() and (root / "restore-kit/manage.sh").is_file()
    ram.mkdir(parents=True)
    (ram / "hotspot").write_text("started\n")  # 0.8.0: patched uaputl marker
    (ram / "runtime.log").write_text(
        f"Boot: btstack held 3s for the boot decision.\nIdentity: all firmware files match.\n"
        f"peer {MAC} connected\nuap ssid=HomeNet passphrase=secret\nVIN=WP0ZZZ00ZTS000000\n")
    (unit / "tmp/pcm4-hmi-health.txt").write_text("PCM4HMI1\nphase=idle\ngate=main\nEND1\n")
    (unit / "tmp/pcm4-hmi.log").write_text("1000 watchdog gate main\n")
    (unit / "tmp/pcm4-smi-callback.log").write_text(
        f"1734567890123 auto-deactivate skipped for wireless device {MAC}\n"
        "1734567890124 stale device-gone dropped id 0123456789abcdef0123\n"
        "1734567890125 device name=Alice iPhone\nimsi 460001234567890\n")
    (unit / "tmp/pcm4-bt-callback.log").write_text("Bluetooth name notification requested via terminalmode\n")
    (unit / "tmp/carplay_hook.log").write_text("hook loaded\nroute guidance: destination Main Street\n")
    (unit / "tmp/pcm4-db-settings-a").write_text("profile=256\n")
    (unit / "tmp/pcm4ac-page-health").write_text("result=ready\n")
    (unit / "tmp/pcm4ac-hmi-input").write_text("PCM4INPUT1\nkeys=3 leaves=2 last_key=27 last_key_ms=900 last_leave_ms=1200\nEND1\n")
    dmdt = unit / "mnt/app/eso/bin/apps/dmdt"
    dmdt.parent.mkdir(parents=True, exist_ok=True)
    dmdt.write_text('#!/bin/sh\necho "dmdt $1 IPL=$IPL_CONFIG_DIR"\n[ "$1" != gs ] || sleep 30\n')
    dmdt.chmod(0o755)
    env = dict(env, PCM4_BOOTCARD_DMDT_SHA256=hashlib.sha256(dmdt.read_bytes()).hexdigest())
    # 0.7.5: stand-ins for the unit's sloginfo (prints the "ring" file) and pidin.
    fakebin, ring = work / "fakebin", work / "ring.txt"
    fakebin.mkdir()
    (fakebin / "sloginfo").write_text(f'#!/bin/sh\ncat "{ring}" 2>/dev/null\n')
    (fakebin / "pidin").write_text('#!/bin/sh\necho "pidin $*"\necho "  4102   7 ifs/jre/bin/j9  12 r CONDVAR    (0x7a8f10)"\n')
    for tool in fakebin.iterdir():
        tool.chmod(0o755)
    env = dict(env, PATH=f"{fakebin}:{env.get('PATH') or os.environ['PATH']}")
    early = ("Jan 01 00:00:01.552    5 10000     0 00:00:01.551 DisplayManager BENCH_Startup 2 -1 entering main\n"
             "Jan 01 00:00:04.792    5 10107   1001 00:00:04.792 MMX BENCH_Startup: LastmodeHandler#initLastmode(0, 7)\n"
             f"Jan 01 00:00:05.000    5 10107   1001 MMX BENCH_Startup: BTAPP device {MAC} name=Alice iPhone\n"
             f"Jan 01 00:00:05.100    5 10107   1001 MMX BENCH_Startup: BTAPP peer {MAC} seen\n"
             "Jan 01 00:00:05.200    5 10000     0 unrelated line\n")
    late = ("Jan 01 00:00:04.792    5 10107   1001 00:00:04.792 MMX BENCH_Startup: LastmodeHandler#initLastmode(0, 7)\n"
            "Jan 01 00:00:40.000    5 10107   1001 00:00:40.000 MMX BENCH_Startup: StartupManager#updateDomainState(Media, 0x17664)\n"
            "Jan 01 00:01:10.000    5 10107   1001 00:01:10.000 MMX BENCH_Startup: StartupFinished#run() - HMI STARTUP FINISHED\n")
    ring.write_text(early)
    flash = tree(unit)

    def boot(hook_body="", mount=None, expect_exit=0):
        shutil.rmtree(gate, ignore_errors=True)
        gate.mkdir()
        hook = work / "hook.sh"
        hook.write_text("t=$1\n" + hook_body)
        extra = {"PCM4_BOOTCARD_HOOK": str(hook)}
        if mount:
            (work / "mount.sh").write_text(mount)
            extra["PCM4_BOOTCARD_MOUNT"] = str(work / "mount.sh")
        result = subprocess.run(["sh", str(script)], env=dict(env, **extra), text=True, capture_output=True,
                                timeout=240)
        assert result.returncode == expect_exit, result
        return (gate / "result.txt").read_text()

    def card(*files):
        shutil.rmtree(slot, ignore_errors=True)
        slot.mkdir(parents=True)
        for name in files:
            (slot / name).write_text("\n")

    checks = []

    # 1. No card at all: noted at 20 s, watched until 600 s, nothing written.
    out = boot()
    assert "t=20s no card yet" in out and "t=600s no card by the end" in out, out
    assert not (gate / "pid").exists(), out
    assert tree(unit) == flash
    checks.append("no card")

    # 2. 0.6.12: cards the unit mounts late are still seen. A log card at
    # 260 s is too late for its snapshots and ignored; a restore card
    # inserted at 100 s is taken (here read-only, so it stops at the rename).
    shutil.rmtree(slot.parent, ignore_errors=True)
    out = boot(f'[ "$t" -lt 260 ] || {{ mkdir -p "{slot}"; : > "{slot}/pcm4-log.txt"; }}\n')
    assert "t=20s no card yet" in out and "t=320s no request 60s after the card appeared" in out, out
    assert not (slot / "pcm4ac-kit").exists(), out
    shutil.rmtree(slot.parent, ignore_errors=True)
    out = boot(f'[ "$t" -lt 100 ] || [ -d "{slot}" ] || {{ mkdir -p "{slot}"; : > "{slot}/pcm4-restore.txt"; '
               f'chmod 555 "{slot}"; }}\n')
    assert "t=100s pcm4-restore.txt on" in out and "cannot be written" in out, out
    slot.chmod(0o755)
    assert (slot / "pcm4-restore.txt").is_file() and tree(unit) == flash
    shutil.rmtree(slot.parent, ignore_errors=True)
    out = boot(f'[ "$t" -lt 25 ] || {{ mkdir -p "{slot}"; : > "{slot}/pcm4-log.txt"; }}\n')
    assert "t=25s pcm4-log.txt on" in out and "logging done" in out, out
    assert (slot / "pcm4ac-kit/bootlogs/boot-0001/snap-060s.txt").is_file(), out
    shutil.rmtree(slot.parent, ignore_errors=True)
    checks.append("late cards: log at 25 s taken, at 260 s ignored (watch ends at 320 s); restore at 100 s taken")

    # 3. A card without a request: noted 2 s after it appeared, watch ends
    # 60 s after it appeared (0.6.12).
    card("other.txt")
    out = boot()
    assert "t=2s card without a request yet; watching the slots until 60s" in out, out
    assert "t=60s no request 60s after the card appeared" in out and not (slot / "pcm4ac-kit").exists(), out
    checks.append("card without request")

    # 4. Log card at boot: snapshots at 1, 3 min, every 5 min to 30, every 10 to 2 h (rc5), with Collect's privacy.
    card("pcm4-log.txt")
    out = boot()
    folder = slot / "pcm4ac-kit/bootlogs/boot-0001"
    names = sorted(p.name for p in folder.iterdir())
    assert names == sorted(["callbacks-hook.txt", "hmi-log.txt", "hmi-threads-120s.txt", "runtime.txt",
                            "startup-log.txt", "wifi-ap.txt"]
                           + [f"{kind}-{when:03d}s.txt" for kind in ("display", "snap") for when in LOG_TIMES]), names
    # 0.8.0-rc3: the hotspot marker at each snapshot (the last one written wins the file).
    assert f"hotspot marker at {LAST}s: started" in (folder / "wifi-ap.txt").read_text()
    calls = (folder / "callbacks-hook.txt").read_text()
    assert "auto-deactivate skipped" in calls and "stale device-gone dropped id <id>" in calls, calls
    assert "Alice" not in calls and "460001234567890" not in calls and "Main Street" not in calls, calls
    assert "Bluetooth name notification requested" in calls and "hook loaded" in calls, calls
    assert "-- /tmp/pcm4-hook.log: absent" in calls, calls
    shown = (folder / "display-060s.txt").read_text()
    assert "dmdt gc IPL=/etc/eso/production" in shown and "dmdt gs" in shown, shown
    assert "(query stopped after 5s)" in shown and "sloginfo unavailable" in shown or "system log" in shown, shown
    snap = (folder / "snap-060s.txt").read_text()
    assert "profile=256" in snap and "pcm4-db-settings-b: absent" in snap and "result=ready" in snap, snap
    assert "keys=3 leaves=2 last_key=27" in snap, snap  # 0.7.15 HMI input counts
    assert "HMI add-on jar" in snap and "wireless CarPlay v0." in snap and "not captured" in snap, snap
    assert "logging done" in out, out
    text = "".join(p.read_text() for p in folder.iterdir())
    assert MAC not in text and "HomeNet" not in text and "secret" not in text and "WP0ZZZ" not in text, text
    assert "Boot: btstack held 3s" in text and "phase=idle" in text and "<redacted>" in text
    assert (slot / "pcm4-log.txt").is_file() and (slot / "pcm4ac-kit/bootlogs/counter").read_text() == "1\n"
    assert tree(unit) == flash
    # Later boots: a dmdt that answers at once (keeps the test fast).
    dmdt.write_text('#!/bin/sh\necho "dmdt $1"\n')
    env = dict(env, PCM4_BOOTCARD_DMDT_SHA256=hashlib.sha256(dmdt.read_bytes()).hexdigest())
    flash = tree(unit)
    checks.append("log card: 17 snapshots to 2 h, privacy, callbacks/hook, dmdt gc/gs bounded")

    # 4b. 0.7.5 start-up trace. The ring loses its early lines at 30 s and has
    # later ones: startup-log.txt keeps every line once, in order, without
    # identifiers; lines of other channels are not copied. The HMI start-up
    # flag is absent, so the thread states are listed once at 120 s.
    assert "HMI start-up NOT finished at 120s" in out and out.count("listing the HMI thread states") == 1, out
    threads = (folder / "hmi-threads-120s.txt").read_text()
    assert "thread states at 120s" in threads and "pidin -p j9" in threads and "CONDVAR" in threads, threads
    card("pcm4-log.txt")
    ring.write_text(early)
    out = boot(f'[ "$t" != 30 ] || cat > "{ring}" <<"RING"\n{late}RING\n'
               f'[ "$t" != 100 ] || : > "{unit}/tmp/startupFinishedFlag"\n')
    folder = slot / "pcm4ac-kit/bootlogs/boot-0001"
    trace = (folder / "startup-log.txt").read_text().splitlines()
    assert trace[0].startswith("== PCM start-up trace"), trace
    keys = ["entering main", "initLastmode(0, 7)", "peer <redacted> seen", "updateDomainState(Media", "HMI STARTUP FINISHED"]
    assert len(trace) == 6 and all(key in line for key, line in zip(keys, trace[1:])), trace
    text = "".join(p.read_text() for p in folder.iterdir())
    assert MAC not in text and "Alice" not in text and "unrelated" not in "\n".join(trace), text
    assert "HMI start-up finished before 120s" in out and "NOT finished" not in out, out
    assert not (folder / "hmi-threads-120s.txt").exists(), sorted(p.name for p in folder.iterdir())
    # First 1500 lines only; a card seen at 130 s still gets the trace and the check.
    (unit / "tmp/startupFinishedFlag").unlink()
    ring.write_text("".join(f"Jan 01 00:00:{n % 60:02d}.{n:04d}  5 10107 1001 MMX BENCH_Startup: step {n}\n" for n in range(1800)))
    shutil.rmtree(slot.parent, ignore_errors=True)
    out = boot(f'[ "$t" -lt 130 ] || {{ mkdir -p "{slot}"; : > "{slot}/pcm4-log.txt"; }}\n')
    trace = (folder / "startup-log.txt").read_text().splitlines()
    assert len(trace) == 1501 and trace[1].endswith("step 0") and trace[-1].endswith("step 1499"), len(trace)
    assert "HMI start-up NOT finished at 131s" in out and (folder / "hmi-threads-120s.txt").is_file(), out
    ring.write_text(early)
    card("pcm4-log.txt")
    boot()
    assert tree(unit) == flash
    checks.append("start-up trace: early and late takes merged once, redacted, 1500 lines; thread states only when unfinished")

    # 5. 21 more boots: the counter goes on, only the last 20 folders stay.
    for _ in range(21):
        boot()
    kept = sorted(p.name for p in (slot / "pcm4ac-kit/bootlogs").glob("boot-*"))
    assert kept == [f"boot-{n:04d}" for n in range(3, 23)], kept
    # A lost counter file does not reuse or prune the newest folder.
    (slot / "pcm4ac-kit/bootlogs/counter").unlink()
    boot()
    assert (slot / "pcm4ac-kit/bootlogs/boot-0023").is_dir() and (slot / "pcm4ac-kit/bootlogs/boot-0022").is_dir()
    checks.append("rotation to 20, counter on the card")

    # 6. Card removed before 3 min: the 1 min snapshot stays, no error.
    card("pcm4-log.txt")
    out = boot(f'[ "$t" != 100 ] || mv "{slot}" "{work}/removed"\n')
    removed = work / "removed/pcm4ac-kit/bootlogs/boot-0001"
    assert (removed / "snap-060s.txt").is_file() and not (removed / "snap-180s.txt").exists()
    assert "gone at 180s" in out and f"gone at {LAST}s" in out and not slot.exists(), out
    shutil.rmtree(work / "removed")
    checks.append("removed before 3 min")

    # 7. Read-only card: no logs; a working SD remount: logs.
    card("pcm4-log.txt")
    slot.chmod(0o555)
    out = boot()
    assert "t=0s card read-only for now; retrying every 5s until 120s, snapshots kept in RAM" in out, out
    assert "t=60s logs written at 060s" in out, out
    assert "t=120s pcm4-log.txt found but the card is read-only: no logs" in out, out
    assert not (slot / "pcm4ac-kit").exists() and not (gate / "staged").exists(), out
    out = boot(mount=f'[ "$1" = "{slot}" ] && chmod 755 "$1"\n')
    assert "logging done" in out and (slot / f"pcm4ac-kit/bootlogs/boot-0001/snap-{LAST}s.txt").is_file(), out
    assert "retrying" not in out, out
    shutil.rmtree(slot / "pcm4ac-kit")
    # 0.6.14: read-only at boot, writable at 90 s (as on the CN unit): the
    # 60 s snapshot is taken at 60 s into RAM (the stock HMI log is a
    # fixed-size ring) and copied at 90 s, then 180 s and 300 s as usual.
    slot.chmod(0o555)
    out = boot(f'[ "$t" != 88 ] || chmod 755 "{slot}"\n')
    assert "retrying every 5s until 120s" in out and "t=60s logs written at 060s" in out, out
    assert "t=90s card writable now" in out and "t=90s staged snapshots copied to the card" in out, out
    folder = slot / "pcm4ac-kit/bootlogs/boot-0001"
    assert "logging done" in out and not (gate / "staged").exists(), out
    names = sorted(p.name for p in folder.iterdir())
    assert "snap-060s.txt" in names and "display-060s.txt" in names and f"snap-{LAST}s.txt" in names, names
    # The request removed while waiting: given up, nothing written.
    shutil.rmtree(slot / "pcm4ac-kit")
    slot.chmod(0o555)
    out = boot(f'[ "$t" != 30 ] || {{ chmod 755 "{slot}"; rm -f "{slot}/pcm4-log.txt"; chmod 555 "{slot}"; }}\n')
    assert "t=30s pcm4-log.txt gone while waiting for a writable card" in out, out
    slot.chmod(0o755)
    assert not (slot / "pcm4ac-kit").exists() and not (gate / "staged").exists(), out
    assert tree(unit) == flash
    checks.append("read-only card: retried to 120 s; SD remount; writable at 90 s logs then")

    # 7b. A dmdt that is not the verified build never runs.
    verified = env
    env = dict(env, PCM4_BOOTCARD_DMDT_SHA256="0" * 64)
    card("pcm4-log.txt")
    boot()
    shown = next((slot / "pcm4ac-kit/bootlogs").glob("boot-*/display-060s.txt")).read_text()
    assert "dmdt is not the verified build: skipped" in shown and "IPL=" not in shown, shown
    env = verified
    checks.append("unverified dmdt skipped")

    # 8. Restore card on a read-only card: nothing renamed or changed, components off.
    card("pcm4-restore.txt", "pcm4-log.txt")
    slot.chmod(0o555)
    out = boot()
    assert "cannot be written" in out and "restore requested" not in out, out
    slot.chmod(0o755)
    assert (slot / "pcm4-restore.txt").is_file() and tree(unit) == flash
    checks.append("restore request on read-only card skipped")

    # 9. Restore card on a running system (wireless runtime live; it stops when
    # manage.sh sets resetting, as with GEM Restore stock): rename first, wait
    # 60 s, restore from the installed files, log on the card.
    state = unit / "mnt/persist/pcm4-wireless"
    (ram / "active").touch()
    (ram / "runtime.pid").write_text("1\n")
    runtime = subprocess.Popen(["sh", "-c", f'n=0; while [ ! -f "{state}/resetting" ] && [ "$n" -lt 900 ]; do '
                                            f'sleep .1; n=$((n + 1)); done; sleep 2; rm -f "{ram}/runtime.pid"'])
    out = boot(f'[ "$t" != 30 ] || [ -f "{slot}/pcm4-restore-done.txt" ] || touch "{work}/not-renamed-early"\n')
    runtime.wait(timeout=5)
    assert not (work / "not-renamed-early").exists()
    assert not (slot / "pcm4-restore.txt").exists() and (slot / "pcm4-restore-done.txt").is_file()
    log = (slot / "pcm4ac-kit/logs/restore-at-boot-0001.txt").read_text()
    assert "DONE: CarPlay files are back to stock." in log and "restore finished (exit=0)" in log, log
    assert "take effect at the NEXT restart" in log and "restore starts at 60s" in log, log
    assert "restore exit=0" in out and not (slot / "pcm4ac-kit/bootlogs").exists(), out
    assert not root.exists() and not (unit / "mnt/persist/pcm4-wireless").exists()
    assert not (unit / "mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar").exists()
    assert all(t.read_bytes() == s.read_bytes() for t, s in originals.items())
    assert not (run / "pcm4-restore-kit").exists() and not (run / ".pcm4-wireless-install").exists()
    checks.append("restore at boot from installed files")
    if unit / "mnt/app/armle/sbin/uaputl" in originals:
        assert "uaputl: stock file restored." in log, log
        checks.append("restore at boot put the stock uaputl back")
    connman = unit / "mnt/app/eso/bin/apps/connectionmanager"
    if connman in originals and hashlib.sha256(originals[connman].read_bytes()).hexdigest()[:8] in (
            "040b5370", "5995c1bb", "1a0d8fcf"):
        assert "connectionmanager: stock file restored." in log, log
        checks.append("restore at boot put the stock connectionmanager back")

    # 10. Later boots: the services are stock again (no dispatcher, no
    # pcm4-bootcard.sh), so a new request on the card does nothing.
    (slot / "pcm4-restore.txt").write_text("\n")
    stock_tree = tree(unit)
    assert not script.exists() and b"boot.sh" not in (unit / "mnt/app/eso/bin/apps/btstack").read_bytes()
    assert (slot / "pcm4-restore.txt").is_file() and tree(unit) == stock_tree
    checks.append("repeated boots after restore")
    print("PASS bootcard: " + "; ".join(checks))


BOOT_FAKE_CARD = """#!/bin/sh
echo started >> "$PCM4_WIRELESS_ROOT_PREFIX/bootcard-starts"
sleep 3
echo finished >> "$PCM4_WIRELESS_ROOT_PREFIX/bootcard-starts"
"""


def boot_gating(repo, work):
    """boot.sh with stand-in services: pcm4-bootcard.sh starts once per boot,
    detached, and neither the services nor the runtime wait for it."""
    import time
    checks = []
    for restore_file in (False, True):
        unit = work / f"gate-{restore_file}"
        root = unit / "mnt/app/root/pcm4-wireless"
        state = unit / "mnt/persist/pcm4-wireless"
        for path in (root / "wired", root / "wireless", state, unit / "ramdisk/var/run", unit / "tmp"):
            path.mkdir(parents=True)
        (state / "enabled").touch()
        shutil.copy(repo / "boot.sh", root / "boot.sh")
        (root / "pcm4-bootcard.sh").write_text(BOOT_FAKE_CARD)
        (root / "identity.manifest").write_text("x\n")
        (root / "identity-check.sh").write_text("ident_profile() { return 0; }\n")
        for name, body in (("runtime.sh", f': > "{unit}/runtime-ran"\n'),
                           ("si_startup", 'echo "wireless SI"\n'), ("wireless/btstack", 'echo "wireless BT"\n'),
                           ("wired/smartphone_integrator", 'echo "wired SI"\n'), ("wireless/smartphone_integrator", ":\n")):
            (root / name).write_text("#!/bin/sh\n" + body)
            (root / name).chmod(0o755)
        if restore_file:
            (unit / "fs/sda0").mkdir(parents=True)
            (unit / "fs/sda0/pcm4-restore.txt").touch()
        env = dict(os.environ, PCM4_WIRELESS_ROOT_PREFIX=str(unit))
        took = []
        for service, expected in (("btstack", "wireless BT"), ("smartphone_integrator", "wireless SI")):
            began = time.monotonic()
            result = subprocess.run(["sh", str(root / "boot.sh"), service], env=env, text=True,
                                    capture_output=True, timeout=20)
            took.append(time.monotonic() - began)
            assert result.returncode == 0 and result.stdout.strip() == expected, result
        assert max(took) < 2.5, took
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline and not (unit / "runtime-ran").exists():
            time.sleep(.1)
        assert (unit / "runtime-ran").exists(), "runtime waited"
        assert (unit / "bootcard-starts").read_text() == "started\n", "bootcard not started once"
        time.sleep(3.5)
        assert (unit / "bootcard-starts").read_text() == "started\nfinished\n", "bootcard did not survive"
        checks.append(f"{'restore file' if restore_file else 'no card'}: services in "
                      f"{max(took):.2f}s, runtime at once, one detached pcm4-bootcard")
    print("PASS boot.sh: " + "; ".join(checks))
    lsd_gating(work)
    lsd_nav_wait(work)


def lsd_hook(unit):
    """The lines package_region appends to the wired lsd.sh, on the host root."""
    from package_region import LSD_WATCHER
    text = LSD_WATCHER.decode()
    assert text.count("/mnt/app/root/pcm4-bootcard/pcm4-bootcard.sh") == 3 and "/ramdisk/var/run/pcm4-bootcard" in text
    return (text.replace("/mnt/app/root/pcm4-bootcard", f"{unit}/mnt/app/root/pcm4-bootcard")
            .replace("/ramdisk/var/run", f"{unit}/ramdisk/var/run"))


def lsd_gating(work):
    """0.6.7: the wired lsd.sh starts the Alt Screen only copy once per boot,
    detached, without waiting; with wireless too, one copy per boot."""
    import time
    checks = []
    expected = {"alt-only": "wired started\nwired finished\n", "alt-only, lsd twice": "wired started\nwired finished\n",
                "wireless first": "started\nfinished\n", "lsd first": "wired started\nwired finished\n",
                "no copy": "", "failing copy": ""}
    for case, want in expected.items():
        unit = work / ("lsd-" + "".join(c for c in case if c.isalnum()))
        copy = unit / "mnt/app/root/pcm4-bootcard"
        root = unit / "mnt/app/root/pcm4-wireless"
        state = unit / "mnt/persist/pcm4-wireless"
        for path in (copy, unit / "ramdisk/var/run", unit / "tmp"):
            path.mkdir(parents=True)
        if case == "failing copy":
            (copy / "pcm4-bootcard.sh").write_text("echo oops >&2\nexit 3\n")
        elif case != "no copy":
            (copy / "pcm4-bootcard.sh").write_text(BOOT_FAKE_CARD.replace("echo started", "echo wired started")
                                                   .replace("echo finished", "echo wired finished"))
        if case in ("wireless first", "lsd first"):
            for path in (root / "wired", root / "wireless", state):
                path.mkdir(parents=True)
            (state / "enabled").touch()
            shutil.copy(Path(__file__).resolve().parent / "boot.sh", root / "boot.sh")
            (root / "pcm4-bootcard.sh").write_text(BOOT_FAKE_CARD)
            (root / "identity.manifest").write_text("x\n")
            (root / "identity-check.sh").write_text("ident_profile() { return 0; }\n")
            for name, body in (("runtime.sh", ":\n"), ("si_startup", 'echo "wireless SI"\n'),
                               ("wireless/btstack", 'echo "wireless BT"\n'), ("wired/smartphone_integrator", ":\n"),
                               ("wireless/smartphone_integrator", ":\n")):
                (root / name).write_text("#!/bin/sh\n" + body)
                (root / name).chmod(0o755)
        env = dict(os.environ, PCM4_WIRELESS_ROOT_PREFIX=str(unit))
        # Stand-in lsd.sh: the appended lines, then a marker that lsd.sh went on.
        lsd = unit / "lsd.sh"
        lsd.write_text("#!/bin/sh\n" + lsd_hook(unit) + f'echo "lsd went on" > "{unit}/lsd-done"\n')

        def run_lsd():
            began = time.monotonic()
            result = subprocess.run(["sh", str(lsd)], env=env, text=True, capture_output=True, timeout=20)
            assert result.returncode == 0 and result.stdout == "" and result.stderr == "", result
            assert (unit / "lsd-done").read_text() == "lsd went on\n"
            return time.monotonic() - began

        def run_boot():
            result = subprocess.run(["sh", str(root / "boot.sh"), "btstack"], env=env, text=True,
                                    capture_output=True, timeout=20)
            assert result.returncode == 0 and result.stdout.strip() == "wireless BT", result

        if case == "wireless first":
            run_boot()
            took = run_lsd()
        elif case == "lsd first":
            took = run_lsd()
            run_boot()
        else:
            took = run_lsd()
            if case == "alt-only, lsd twice":
                took = max(took, run_lsd())
        assert took < 1.5, (case, took)
        time.sleep(3.5)
        starts = (unit / "bootcard-starts").read_text() if (unit / "bootcard-starts").exists() else ""
        assert starts == want, (case, starts)
        assert (unit / "ramdisk/var/run/pcm4-bootcard").is_dir() == (case != "no copy"), case
        checks.append(f"{case}: {('one ' + want.split()[0] + ' copy') if want else 'nothing started'}, "
                      f"lsd.sh went on in {took:.2f}s")
    print("PASS lsd.sh: " + "; ".join(checks))


def lsd_nav_wait(work):
    """0.7.18: the Navigation start wait lines that replace the stock
    WAIT_FOR_MAP_AVAILABLE=20000 line of the wired lsd.sh: the option is set
    once, to 3000|5000|10000 from nav-wait.conf, else to the stock 20000."""
    from package_region import LSD_NAV_WAIT
    text = LSD_NAV_WAIT.decode()
    assert text.count("/mnt/persist/pcm4-wireless/nav-wait.conf") == 3 and text.count("-DWAIT_FOR_MAP_AVAILABLE=") == 1
    checks = []
    cases = {None: 20000, "ms=3000\n": 3000, "ms=5000\n": 5000, "ms=10000\n": 10000, "ms=3000": 3000,
             "ms=4000\n": 20000, "ms=20000\n": 20000, "": 20000, "ms=3000;touch x\n": 20000, "ms=3000 x\n": 20000,
             "seconds=3\n": 20000, "ms=$(touch x)\n": 20000, "ms=3000\nms=5000\n": 3000, "dir": 20000, "unreadable": 20000}
    for i, (body, want) in enumerate(cases.items()):
        unit = work / f"navwait-{i}"
        state = unit / "mnt/persist/pcm4-wireless"
        state.mkdir(parents=True)
        conf = state / "nav-wait.conf"
        if body == "dir":
            conf.mkdir()
        elif body == "unreadable":
            conf.write_text("ms=3000\n"); conf.chmod(0)
        elif body is not None:
            conf.write_text(body)
        lsd = unit / "lsd.sh"
        lsd.write_text('VMOPTIONS="-Xstock"\n' + text.replace("/mnt/persist", f"{unit}/mnt/persist")
                       + 'echo "VMOPTIONS=$VMOPTIONS"\n')
        result = subprocess.run(["sh", str(lsd)], cwd=unit, text=True, capture_output=True, timeout=10)
        if body == "unreadable" and os.geteuid() == 0:
            want = 3000   # root reads it anyway
        assert result.returncode == 0 and result.stdout == f"VMOPTIONS=-Xstock -DWAIT_FOR_MAP_AVAILABLE={want}\n", (body, result)
        assert result.stderr == "" and not (unit / "x").exists(), (body, result)
        checks.append(f"{body!r}: {want}")
    print("PASS lsd.sh navigation wait: " + "; ".join(checks))


def alt_main(card, firmware, stock, work, upgrade_from=None):
    """0.6.7: an Alt Screen only unit (carplay.sh alt-only): the wired copy in
    /mnt/app/root/pcm4-bootcard, no wireless; no card, card without a
    request, log card, restore card (GEM Restore stock path, installed files)."""
    from package_region import LSD_WATCHER
    work = work / "alt"
    work.mkdir()
    checks = []
    if upgrade_from:
        # An older Alt Screen only install, then this card. Before 0.6.7 an
        # Alt-only install had no card check; from 0.6.7 on it has one,
        # which this card replaces with its own.
        sd, unit, env, originals = setup(upgrade_from, firmware, stock, work, action="alt-only")
        old = re.search(r"v(\d+)\.(\d+)\.(\d+)", upgrade_from.name)
        had = old is not None and tuple(map(int, old.groups())) >= (0, 6, 7)
        assert (unit / "mnt/app/root/pcm4-bootcard").exists() == had, upgrade_from.name
        sd = work / "sd-new"
        with ZipFile(card) as archive:
            archive.extractall(sd)
        install(sd, env, "Boot-time SD card check v0.", "alt-only")
        checks.append(f"Alt Screen only upgrade from {upgrade_from.name}")
    else:
        # A restore file that differs from its record: wired CarPlay is
        # installed, the card check is not; the same card intact: it is added.
        def tamper(wireless):
            kit = wireless / "restore-kit/manage.sh"
            kit.write_bytes(kit.read_bytes() + b"# changed\n")
        sd, unit, env, originals = setup(card, firmware, stock, work, action="alt-only", tamper=tamper)
        assert "boot-time SD card check was not installed. Wired CarPlay is not affected." in \
            (unit / "tmp/install-output.txt").read_text()
        assert not (unit / "mnt/app/root/pcm4-bootcard").exists()
        assert (unit / "mnt/app/root/pcm4-projection/enabled").exists()
        assert (unit / "mnt/app/eso/hmi/lsd/lsd.sh").read_bytes().endswith(LSD_WATCHER)
        checks.append("changed restore file on the card: wired installed, card check not")
        sd = work / "sd-good"
        with ZipFile(card) as archive:
            archive.extractall(sd)
        install(sd, env, "Boot-time SD card check v0.", "alt-only")
        checks.append("intact card: card check added")
    copy = unit / "mnt/app/root/pcm4-bootcard"
    root = unit / "mnt/app/root/pcm4-wireless"
    lsd = unit / "mnt/app/eso/hmi/lsd/lsd.sh"
    assert (copy / "pcm4-bootcard.sh").is_file() and (copy / "restore-kit/pcm4ac-kit/wired/action.sh").is_file()
    assert not root.exists() and lsd.read_bytes().endswith(LSD_WATCHER)
    from package_region import LSD_NAV_WAIT
    assert lsd.read_bytes().count(LSD_NAV_WAIT) == 1 and lsd.read_bytes().count(b"-DWAIT_FOR_MAP_AVAILABLE=") == 1, \
        "0.7.18 navigation wait lines"
    assert (unit / "mnt/app/root/pcm4-projection/enabled").exists()
    rows = (copy / "payload.sha256").read_text().splitlines()
    for row in rows:
        digest, rel = row.split("  ", 1)
        assert hashlib.sha256((copy / rel).read_bytes()).hexdigest() == digest, rel
    assert not any(r.endswith(("runtime.sh", "boot.sh", "libcarplay_hook.so", "wireless-daemon")) for r in rows), rows
    before = tree(unit)
    result = subprocess.run(["sh", str(sd / "pcm4-wireless/carplay.sh"), "alt-only"], env=env, text=True,
                            capture_output=True, timeout=120)
    assert result.returncode == 0 and "are already installed" in result.stdout, result
    assert "card check" not in result.stdout and tree(unit) == before, result
    checks.append("repeat alt-only: nothing rewritten")

    run = unit / "ramdisk/var/run"
    gate = run / "pcm4-bootcard"
    slot = unit / "fs/sda0"
    script = copy / "pcm4-bootcard.sh"
    (unit / "tmp/pcm4-hmi-health.txt").write_text("PCM4HMI1\nphase=idle\ngate=main\nEND1\n")
    (unit / "tmp/pcm4ac-page-health").write_text("result=ready\n")
    flash = tree(unit)

    def boot():
        shutil.rmtree(gate, ignore_errors=True)
        gate.mkdir()
        hook = work / "hook.sh"
        hook.write_text("t=$1\n")
        result = subprocess.run(["sh", str(script)], env=dict(env, PCM4_BOOTCARD_HOOK=str(hook)), text=True,
                                capture_output=True, timeout=240)
        assert result.returncode == 0, result
        return (gate / "result.txt").read_text()

    def card_files(*files):
        shutil.rmtree(slot, ignore_errors=True)
        slot.mkdir(parents=True)
        for name in files:
            (slot / name).write_text("\n")

    out = boot()
    assert "t=20s no card yet" in out and "t=600s no card by the end" in out and tree(unit) == flash, out
    checks.append("no card")
    card_files("other.txt")
    out = boot()
    assert "t=2s card without a request" in out and "t=60s no request 60s after" in out, out
    assert not (slot / "pcm4ac-kit").exists() and tree(unit) == flash, out
    checks.append("card without request")
    card_files("pcm4-log.txt")
    out = boot()
    folder = slot / "pcm4ac-kit/bootlogs/boot-0001"
    names = sorted(p.name for p in folder.iterdir())
    assert f"snap-{LAST}s.txt" in names and f"display-{LAST}s.txt" in names and "logging done" in out, (names, out)
    snap = (folder / "snap-060s.txt").read_text()
    assert "Alt Screen only (wired CarPlay, no wireless) v0." in snap and "the wired copy v0." in snap, snap
    assert "wireless CarPlay: not installed" in snap and "present /mnt/app/root/pcm4-projection/enabled" in snap, snap
    assert "HMI add-on jar: this version" in snap and "result=ready" in snap, snap
    assert "pcm4-wireless/" not in snap and "trial.pending" not in snap, snap
    assert tree(unit) == flash
    checks.append("log card: all snapshots, wireless sections skipped")
    card_files("pcm4-restore.txt")
    out = boot()
    assert not (slot / "pcm4-restore.txt").exists() and (slot / "pcm4-restore-done.txt").is_file(), out
    log = (slot / "pcm4ac-kit/logs/restore-at-boot-0001.txt").read_text()
    assert "Installed: Alt Screen only" in log and "from the wired copy's files" in log, log
    assert "DONE: CarPlay files are back to stock." in log and "restore finished (exit=0)" in log, log
    assert "first attempt" not in log and "restore exit=0" in out, (log, out)
    assert not copy.exists() and not root.exists() and not (unit / "mnt/app/root/pcm4-projection").exists()
    assert not (unit / "mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar").exists()
    assert not (unit / "mnt/persist/pcm4-carplay").exists()
    assert all(t.read_bytes() == s.read_bytes() for t, s in originals.items())
    assert not (run / "pcm4-restore-kit").exists()
    checks.append("restore at boot from the wired copy: stock")
    print("PASS alt-only bootcard: " + "; ".join(checks))


if __name__ == "__main__":
    here = Path(__file__).resolve().parent
    keep = os.environ.get("PCM4_TEST_KEEP")
    if keep:
        work = Path(keep)
        shutil.rmtree(work, ignore_errors=True)
        work.mkdir(parents=True)
        boot_gating(here, work)
        main(*(Path(p) for p in sys.argv[1:4]), work, *(Path(p) for p in sys.argv[4:5]))
        alt_main(*(Path(p) for p in sys.argv[1:4]), work, *(Path(p) for p in sys.argv[4:5]))
        raise SystemExit(0)
    with tempfile.TemporaryDirectory(prefix="pcm4-bootcard-") as temporary:
        work = Path(temporary)
        boot_gating(here, work)
        main(*(Path(p) for p in sys.argv[1:4]), work, *(Path(p) for p in sys.argv[4:5]))
        alt_main(*(Path(p) for p in sys.argv[1:4]), work, *(Path(p) for p in sys.argv[4:5]))
