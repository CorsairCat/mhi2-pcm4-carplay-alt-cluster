#!/usr/bin/env python3
"""Host test for reboot.sh (GEM Advanced "Reboot PCM").

Runs the real script under /bin/sh against a fake unit root
(PCM4_WIRELESS_ROOT_PREFIX) whose bin/on records its arguments and whose
bin/pidin prints a chosen process list: a free unit restarts through
"on -f rcc /usr/apps/mib2_ioc_flash reboot" after the delay; a running
wireless action (lock), M.I.B. job, CarPlay install/restore process or a
missing IOC tool is refused without a restart; the script's own grep
pattern in the process list does not count as a running action.
"""
from pathlib import Path
import subprocess
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
SCRIPT = HERE / "reboot.sh"
TOOL = "/usr/apps/mib2_ioc_flash"


def unit(root, processes="", tool=True):
    (root / "bin").mkdir(parents=True)
    on = root / "bin/on"
    on.write_text('#!/bin/sh\necho "$*" >> "${0%/*}/../on-calls"\n')
    on.chmod(0o755)
    pidin = root / "bin/pidin"
    (root / "processes").write_text(processes)
    pidin.write_text('#!/bin/sh\ncat "${0%/*}/../processes"\n')
    pidin.chmod(0o755)
    if tool:
        path = root / ("net/rcc" + TOOL).lstrip("/")
        path.parent.mkdir(parents=True)
        path.write_text("")
    (root / "ramdisk/var/run").mkdir(parents=True)


def run(root):
    return subprocess.run(["/bin/sh", str(SCRIPT)], capture_output=True, text=True, timeout=10,
                          env={"PATH": "/usr/bin:/bin", "PCM4_WIRELESS_ROOT_PREFIX": str(root),
                               "PCM4_REBOOT_DELAY": "0"})


def calls(root, wait):
    f = root / "on-calls"
    end = time.time() + wait
    while time.time() < end and not f.exists():
        time.sleep(0.05)
    return f.read_text() if f.exists() else ""


def check(ok, what):
    if not ok:
        print(f"FAIL: {what}")
        sys.exit(1)


def refused(root, what):
    r = run(root)
    check(r.returncode == 2 and "REFUSED" in r.stdout and "Nothing restarted" in r.stdout, f"{what}: {r.stdout!r}")
    check(calls(root, 0.5) == "", f"{what}: no restart")


def main():
    with tempfile.TemporaryDirectory() as t:
        t = Path(t)
        free = t / "free"
        unit(free, "  1 /proc/boot/procnto\n4711 /bin/sh /net/mmx/fs/sda0/pcm4-wireless/entry.sh reboot\n"
                   "4712 grep -c -e [p]cm4-wireless/carplay.sh -e [p]cm4-wireless/manage.sh -e [p]cm4ac-kit/wired/\n")
        r = run(free)
        check(r.returncode == 0 and "Restarting the PCM in 0 seconds." in r.stdout and "hold the power button" in r.stdout,
              f"free unit: {r.stdout!r} {r.stderr!r}")
        check(calls(free, 5).strip() == f"-f rcc {TOOL} reboot", "free unit: IOC restart on RCC")

        lock = t / "lock"
        unit(lock)
        (lock / "ramdisk/var/run/.pcm4-wireless-install").mkdir()
        refused(lock, "wireless action lock")

        mib = t / "mib"
        unit(mib)
        (mib / "net/rcc/dev/shmem").mkdir(parents=True)
        (mib / "net/rcc/dev/shmem/flash.mib").write_text("")
        refused(mib, "M.I.B. flash")

        for name, line in (("install", "/bin/sh /net/mmx/fs/sda0/pcm4-wireless/carplay.sh install"),
                           ("manage", "/bin/sh /net/mmx/fs/sda0/pcm4-wireless/manage.sh reset"),
                           ("wired", "/bin/sh /net/mmx/fs/sda0/pcm4ac-kit/wired/complete.sh")):
            busy = t / name
            unit(busy, f"  1 /proc/boot/procnto\n4800 {line}\n")
            refused(busy, f"running {name}")

        none = t / "none"
        unit(none, tool=False)
        refused(none, "IOC tool missing")
    print("reboot PASS")


if __name__ == "__main__":
    main()
