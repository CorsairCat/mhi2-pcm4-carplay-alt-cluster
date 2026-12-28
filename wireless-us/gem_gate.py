#!/usr/bin/env python3
"""Verify the wireless scripts and exercise the Full R2 GEM launch path."""
import argparse
import os
import signal
from hashlib import sha256
from pathlib import Path
import re
import subprocess
import tempfile
import time


ENTRY = "pcm4-wireless/entry.sh"
WRAPPER = "esd/scripts/pcm4-wireless-"
ONE_PRESS = "esd/scripts/pcm4-carplay-"
DISPATCH = "pcm4-wireless/dispatch/"
QNX_SHELL = b"""qnx_unset() { return 1; }
uname() { echo QNX; }
mkdir() {
    command mkdir "$@" || return
    if [ ! -e "$card/remounted" ]; then
        command mkdir "$log"
    fi
}
mount() {
    [ "$1" = -uw ] && [ "$2" = "${card%/*}" ] || return 1
    command rmdir "$log" && : > "$card/remounted"
}
"""
QNX_ALIAS_FUNCTION = re.compile(
    rb"\s*(?:function\s+)?(autoload|functions|hash|history|integer|local|login|"
    rb"newgrp|nohup|r|stop|suspend|type)\s*\(\s*\)"
)
MOCK_MANAGE = """#!/bin/sh
if [ "$1" = install ]; then
    for attempt in 1 2 3 4 5; do
        [ ! -f "${0%/*}/install-release" ] || break
        sleep 1
    done
    [ -f "${0%/*}/install-release" ] || exit 98
fi
echo "MMX manager ran $1"
"""
# Universal card: the wrappers run pcm4-select/select.sh first (its own tests
# are test_universal_card.py); here it only reports a region and hands off.
SELECT = "pcm4-select/select.sh"
MOCK_SELECT = """#!/bin/sh
echo 'Region: gate stub'
[ "$1" = wireless ] || exit 2
exec /bin/sh "${0%/*}/../pcm4-wireless/entry.sh" "$2"
"""


# Release rule (0.6.16 r3 on, docs/REGION_PORTING.md -> Versions): every card
# carries the log request, the two WLAN coding Advanced items and (0.7.23)
# Reboot PCM.
RELEASE_RULE_FILES = (
    "pcm4-log.txt",
    "esd/scripts/pcm4-wlan-coding-status.sh",
    "esd/scripts/pcm4-wlan-coding-enable.sh",
    "pcm4-wireless/wlan-coding.sh",
    # 0.7.23: Reboot PCM.
    "esd/scripts/pcm4-reboot.sh",
    "pcm4-wireless/reboot.sh",
)


def gate_release_rule(names):
    missing = [name for name in RELEASE_RULE_FILES if name not in names]
    if missing:
        raise ValueError(f"release rule: card lacks {', '.join(missing)}")


def gate_wireless_release(files, sd_mount):
    # Run against the bytes about to be archived, including inherited scripts.
    for name, body in files.items():
        if not name.startswith(("pcm4-wireless/", WRAPPER, ONE_PRESS)):
            continue
        if not (name.endswith(".sh") or name.startswith(DISPATCH)):
            continue
        syntax = subprocess.run(["/bin/sh", "-n", "-s"], input=body,
                                capture_output=True, timeout=4)
        if syntax.returncode:
            detail = syntax.stderr.decode(errors="replace").strip()
            raise ValueError(f"{name}: shell syntax check failed: {detail}")
        if name in ("pcm4-wireless/promotion-check.sh", "pcm4-wireless/saved-readback.sh"):
            read_rules = re.search(rb"(?ms)^read_rules\(\) \{\n(.*?)^\}", body)
            if read_rules and b'"$@"' in read_rules[1]:
                raise ValueError(
                    f"{name}: PF root readback may leave no arguments after shift. "
                    "Use explicit pfctl arguments under QNX nounset."
                )
        for number, line in enumerate(body.splitlines(), 1):
            # QNX ksh expands its default aliases before parsing, so a function
            # with one of these names is a syntax error on the unit only
            # (0.6.1 carplay.sh: stop() became kill -STOP() {).
            alias = QNX_ALIAS_FUNCTION.match(line)
            if alias:
                raise ValueError(
                    f"{name}:{number}: function {alias[1].decode()}() clashes with a QNX ksh default alias."
                )
            if re.match(rb"\s*unset(?:\s|$)", line) and not re.search(
                rb"\|\|\s*(?::|true)\s*(?:#.*)?$", line
            ):
                raise ValueError(f"{name}:{number}: guard unset against the QNX absent-variable failure.")
    for row in files["pcm4-wireless/payload.sha256"].decode().splitlines():
        expected, name = row.split("  ", 1)
        payload = files.get(f"pcm4-wireless/{name}")
        if payload is None or sha256(payload).hexdigest() != expected:
            raise ValueError(f"Wireless staged payload mismatch: {name}")
    if ENTRY in files:
        if f"{ONE_PRESS}install.sh".encode() in files["esd/Launcher-sda0.esd"]:
            exercise_one_press(files, sd_mount)
        else:
            exercise_gem(files, sd_mount)


def gem_sandbox(files, sd_mount, sd, wrappers):
    """The card's entry.sh under a QNX-like shell, mock MMX scripts, wrappers."""
    card = sd / "pcm4-wireless"
    card.mkdir()
    logs = sd / "pcm4ac-kit/logs"
    logs.mkdir(parents=True)
    # Model an absent preload variable and an existing, read-only log directory.
    _, _, entry = files[ENTRY].partition(b"\n")
    entry = re.sub(rb"(?m)^(\s*)unset(?=\s)", rb"\1qnx_unset", entry)
    entry = entry.replace(b"/usr/apps/MIBRoot", str(sd / "MIBRoot").encode())
    (sd / ENTRY).write_bytes(QNX_SHELL + entry)
    (card / "qnx-tools.sh").write_bytes(files["pcm4-wireless/qnx-tools.sh"])
    (card / "manage.sh").write_text(MOCK_MANAGE)
    (card / "carplay.sh").write_text(MOCK_MANAGE)
    if SELECT in files:
        (sd / SELECT).parent.mkdir()
        (sd / SELECT).write_text(MOCK_SELECT)
    menu = files["esd/Launcher-sda0.esd"]
    for name in wrappers:
        source = f"{sd_mount}/{name}".encode()
        if name not in files or source not in menu:
            raise ValueError(f"GEM menu does not launch {name}")
        wrapper = sd / name
        wrapper.parent.mkdir(parents=True, exist_ok=True)
        wrapper.write_bytes(files[name].replace(sd_mount.encode(), str(sd).encode()))
    return card, logs


def exercise_one_press(files, sd_mount):
    """v0.6.1 GEM: one-press actions run in the background; the rest wait."""
    names = {"backup": WRAPPER + "backup.sh", "status": WRAPPER + "status.sh",
             "carplay-install": ONE_PRESS + "install.sh", "carplay-restore": ONE_PRESS + "restore.sh",
             "carplay-alt-only": ONE_PRESS + "alt-only.sh", "carplay-status": ONE_PRESS + "status.sh"}
    with tempfile.TemporaryDirectory(prefix="pcm4-gem-gate-") as temporary:
        sd = Path(temporary)
        card, logs = gem_sandbox(files, sd_mount, sd, names.values())

        def run(action, expected):
            result = subprocess.run(["/bin/sh", str(sd / names[action])], capture_output=True, text=True, timeout=8)
            if SELECT in files:
                expected = ("Region: gate stub",) + tuple(expected)
            if result.returncode or any(marker not in result.stdout for marker in expected):
                raise ValueError(f"GEM {action} failed (exit={result.returncode}): {result.stdout}{result.stderr}")

        run("backup", ("Trying to remount SD1 writable", "MMX manager ran backup", "finished (exit=0)"))
        run("carplay-status", ("MMX manager ran status", "finished (exit=0)"))
        run("carplay-restore", ("Started.", "MMX manager ran restore", "finished (exit=0)"))
        run("carplay-alt-only", ("Started.", "MMX manager ran alt-only", "finished (exit=0)"))
        for action in ("backup", "carplay-status", "carplay-restore"):
            matches = list(logs.glob(f"wireless-{action}-*.txt"))
            if len(matches) != 1 or "MMX manager ran" not in matches[0].read_text():
                raise ValueError(f"GEM {action} did not log the MMX result")
        # GEM may end the launcher (HUP or TERM to its process group) at any
        # time; the one-press job must go on and publish its result.
        launcher = subprocess.Popen(["/bin/sh", str(sd / names["carplay-install"])], stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, text=True, start_new_session=True)
        time.sleep(.5)
        try:
            os.killpg(launcher.pid, signal.SIGTERM)
            os.killpg(launcher.pid, signal.SIGHUP)
        except ProcessLookupError:
            pass
        launcher.communicate(timeout=4)
        (card / "install-release").touch()
        install_log = logs / (logs / "wireless-install-latest.txt").read_text().strip()
        deadline = time.monotonic() + 8
        while "finished (exit=0)" not in install_log.read_text():
            if time.monotonic() >= deadline:
                raise ValueError("GEM Install or upgrade did not publish a successful background result")
            time.sleep(.05)
        run("status", ("MMX manager ran install", "finished (exit=0)"))
        run("carplay-install", ("Started.", "MMX manager ran install", "finished (exit=0)"))


def exercise_gem(files, sd_mount):
    menu = files["esd/Launcher-sda0.esd"]
    actions = ("test", "reset", "install", "status")
    with tempfile.TemporaryDirectory(prefix="pcm4-gem-gate-") as temporary:
        sd = Path(temporary)
        card = sd / "pcm4-wireless"
        card.mkdir()
        logs = sd / "pcm4ac-kit/logs"
        logs.mkdir(parents=True)
        # Model an absent preload variable and an existing, read-only log directory.
        _, _, entry = files[ENTRY].partition(b"\n")
        entry = re.sub(rb"(?m)^(\s*)unset(?=\s)", rb"\1qnx_unset", entry)
        entry = entry.replace(b"/usr/apps/MIBRoot", str(sd / "MIBRoot").encode())
        (sd / ENTRY).write_bytes(QNX_SHELL + entry)
        (card / "qnx-tools.sh").write_bytes(files["pcm4-wireless/qnx-tools.sh"])
        (card / "manage.sh").write_text(MOCK_MANAGE)
        if SELECT in files:
            (sd / SELECT).parent.mkdir()
            (sd / SELECT).write_text(MOCK_SELECT)
        for action in actions:
            name = f"{WRAPPER}{action}.sh"
            source = f"{sd_mount}/{name}".encode()
            if name not in files or source not in menu:
                raise ValueError(f"GEM menu does not launch {name}")
            wrapper = sd / name
            wrapper.parent.mkdir(parents=True, exist_ok=True)
            wrapper.write_bytes(files[name].replace(sd_mount.encode(), str(sd).encode()))

        def run(action, expected):
            command = ["/bin/sh", str(sd / f"{WRAPPER}{action}.sh")]
            result = subprocess.run(command, capture_output=True, text=True, timeout=4)
            if SELECT in files:
                expected = ("Region: gate stub",) + tuple(expected)
            if result.returncode or any(marker not in result.stdout for marker in expected):
                raise ValueError(f"GEM {action} failed (exit={result.returncode}): {result.stdout}{result.stderr}")

        run("test", ("Trying to remount SD1 writable", "MMX manager ran test", "finished (exit=0)"))
        run("reset", ("MMX manager ran reset", "finished (exit=0)"))
        for action in ("test", "reset"):
            matches = list(logs.glob(f"wireless-{action}-*.txt"))
            if len(matches) != 1 or f"MMX manager ran {action}" not in matches[0].read_text():
                raise ValueError(f"GEM {action} did not log the MMX result")
        waits = b"(trap '' 1 15; run_action)" in files[ENTRY]
        if waits:
            # The launcher waits for the result on screen. GEM may end it (HUP
            # or TERM to its process group) at any time; the job must go on.
            command = ["/bin/sh", str(sd / f"{WRAPPER}install.sh")]
            launcher = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                        text=True, start_new_session=True)
            time.sleep(.5)
            try:
                os.killpg(launcher.pid, signal.SIGTERM)
                os.killpg(launcher.pid, signal.SIGHUP)
            except ProcessLookupError:
                pass
            launcher.communicate(timeout=4)
        else:
            run("install", ("Wireless Install started",))
        (card / "install-release").touch()
        install_log = logs / (logs / "wireless-install-latest.txt").read_text().strip()
        deadline = time.monotonic() + 8
        while "finished (exit=0)" not in install_log.read_text():
            if time.monotonic() >= deadline:
                raise ValueError("GEM Install did not publish a successful background result")
            time.sleep(.05)
        run("status", ("MMX manager ran install", "finished (exit=0)"))
        if waits:
            # Undisturbed, the launcher shows the finished result itself.
            run("install", ("Wireless Install started", "MMX manager ran install", "finished (exit=0)"))


if __name__ == "__main__":
    from card_zip import checked_card
    from package import SD

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="A trusted project-built wireless SD ZIP")
    args = parser.parse_args()
    try:
        files = checked_card(args.archive)
        if SELECT in files and "pcm4-wireless/payload.sha256" not in files:
            # Universal card: gate the trees select.sh leaves for each profile.
            from package_region import UNIVERSAL, activate
            for profile in UNIVERSAL:
                view = activate(files, profile)
                gate_wireless_release({name: data for name, (data, _) in view.items()}, SD)
                print(f"Wireless release gate passed for profile {profile}")
        else:
            gate_wireless_release({name: data for name, (data, _) in files.items()}, SD)
    except (KeyError, OSError, ValueError, subprocess.TimeoutExpired) as error:
        parser.exit(1, f"Wireless release gate failed: {error}\n")
    print(f"Wireless release gate passed: {args.archive.name}")
