#!/usr/bin/env python3
"""Verify the wireless scripts and exercise the Full R2 GEM launch path."""
import argparse
from hashlib import sha256
from pathlib import Path
import re
import subprocess
import tempfile
import time


ENTRY = "pcm4-wireless/entry.sh"
WRAPPER = "esd/scripts/pcm4-wireless-"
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


def gate_wireless_release(files, sd_mount):
    # Run against the bytes about to be archived, including inherited scripts.
    for name, body in files.items():
        if not name.startswith(("pcm4-wireless/", WRAPPER)):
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
        exercise_gem(files, sd_mount)


def exercise_gem(files, sd_mount):
    menu = files["esd/Launcher-sda0.esd"]
    actions = ("test", "reset", "install", "status")
    with tempfile.TemporaryDirectory(prefix="pcm4-gem-gate-") as temporary:
        sd = Path(temporary)
        card = sd / "pcm4-wireless"
        card.mkdir()
        logs = sd / "pcm4-tests/logs"
        logs.mkdir(parents=True)
        # Model an absent preload variable and an existing, read-only log directory.
        _, _, entry = files[ENTRY].partition(b"\n")
        entry = re.sub(rb"(?m)^(\s*)unset(?=\s)", rb"\1qnx_unset", entry)
        entry = entry.replace(b"/usr/apps/MIBRoot", str(sd / "MIBRoot").encode())
        (sd / ENTRY).write_bytes(QNX_SHELL + entry)
        (card / "qnx-tools.sh").write_bytes(files["pcm4-wireless/qnx-tools.sh"])
        (card / "manage.sh").write_text(MOCK_MANAGE)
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
            if result.returncode or any(marker not in result.stdout for marker in expected):
                raise ValueError(f"GEM {action} failed (exit={result.returncode}): {result.stdout}{result.stderr}")

        run("test", ("Trying to remount SD1 writable", "MMX manager ran test", "finished (exit=0)"))
        run("reset", ("MMX manager ran reset", "finished (exit=0)"))
        for action in ("test", "reset"):
            matches = list(logs.glob(f"wireless-{action}-*.txt"))
            if len(matches) != 1 or f"MMX manager ran {action}" not in matches[0].read_text():
                raise ValueError(f"GEM {action} did not log the MMX result")
        run("install", ("Wireless Install started",))
        (card / "install-release").touch()
        install_log = logs / (logs / "wireless-install-latest.txt").read_text().strip()
        deadline = time.monotonic() + 4
        while "finished (exit=0)" not in install_log.read_text():
            if time.monotonic() >= deadline:
                raise ValueError("GEM Install did not publish a successful background result")
            time.sleep(.05)
        run("status", ("MMX manager ran install", "finished (exit=0)"))


if __name__ == "__main__":
    from combine_cn import checked_card
    from package import SD

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="A trusted project-built wireless SD ZIP")
    args = parser.parse_args()
    try:
        files = checked_card(args.archive)
        gate_wireless_release({name: data for name, (data, _) in files.items()}, SD)
    except (KeyError, OSError, ValueError, subprocess.TimeoutExpired) as error:
        parser.exit(1, f"Wireless release gate failed: {error}\n")
    print(f"Wireless release gate passed: {args.archive.name}")
