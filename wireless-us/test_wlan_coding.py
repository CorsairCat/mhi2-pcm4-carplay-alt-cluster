#!/usr/bin/env python3
"""Host test for wlan-coding.sh (GEM Advanced WLAN coding utility).

Runs the real script under /bin/sh against a fake unit root
(PCM4_WIRELESS_ROOT_PREFIX) whose eso/bin/apps/pc stores each key in a file:
status off / on, enable writes exactly the three M.I.B. "wlan -a 1" values plus
the commit write, an already-on unit is not written, a failing write reports
FAILED, and a unit without pc is refused.
"""
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
SCRIPT = HERE / "wlan-coding.sh"
KEYS = ("i:0:0x50186008", "i:28442848:514", "b:0:3221356628:8.2")

FAKE_PC = r"""#!/bin/sh
# fake pc: <key> [value]; values in $0.d/<key with : -> _>, writes logged.
d=$0.d
mkdir -p "$d"
f=$d/$(echo "$1" | sed 's/[:.]/_/g')
if [ $# -ge 2 ]; then
    [ -e "$d/fail-write" ] && exit 1
    echo "$1 $2" >> "$d/writes"
    [ "$1" = b:0:1 ] && exit 0
    [ -e "$d/stuck" ] || echo "$2" > "$f"
    exit 0
fi
v=0; [ -f "$f" ] && v=$(cat "$f")
echo "$1: $v"
"""


def run(root, mode):
    return subprocess.run(["/bin/sh", str(SCRIPT), mode], capture_output=True, text=True, timeout=10,
                          env={"PATH": "/usr/bin:/bin", "PCM4_WIRELESS_ROOT_PREFIX": str(root)})


def unit(base):
    root = Path(tempfile.mkdtemp(dir=base))
    apps = root / "eso/bin/apps"
    apps.mkdir(parents=True)
    pc = apps / "pc"
    pc.write_text(FAKE_PC)
    pc.chmod(0o755)
    reader = root / "eso/bin/dumb_persistence_reader"
    reader.write_text("#!/bin/sh\necho 'ns 0 key 4101: 00 11 22'\n")
    reader.chmod(0o755)
    return root, Path(str(pc) + ".d")


def writes(d):
    w = d / "writes"
    return w.read_text().splitlines() if w.exists() else []


def check(ok, what):
    if not ok:
        raise AssertionError(what)


def main():
    with tempfile.TemporaryDirectory(prefix="pcm4-wlan-") as base:
        root, d = unit(base)
        r = run(root, "status")
        check(r.returncode == 0 and "WLAN coding is OFF" in r.stdout and "4101" in r.stdout and not writes(d),
              f"status off: {r.stdout}{r.stderr}")
        r = run(root, "enable")
        check(r.returncode == 0 and "DONE: WLAN coding is ON" in r.stdout, f"enable: {r.stdout}{r.stderr}")
        check(writes(d) == [f"{k} 1" for k in KEYS] + ["b:0:1 0"], f"enable writes {writes(d)}")
        r = run(root, "status")
        check(r.returncode == 0 and "WLAN coding is ON." in r.stdout, f"status on: {r.stdout}")
        r = run(root, "enable")
        check(r.returncode == 0 and "Nothing changed" in r.stdout and len(writes(d)) == 4, "already on: no writes")

        root, d = unit(base)
        d.mkdir()
        (d / "fail-write").touch()
        r = run(root, "enable")
        check(r.returncode == 1 and "FAILED" in r.stdout and "write i:0:0x50186008 failed" in r.stdout, f"fail: {r.stdout}")

        root, d = unit(base)
        d.mkdir()
        (d / "stuck").touch()
        r = run(root, "enable")
        check(r.returncode == 1 and "did not read back as on" in r.stdout, f"no readback: {r.stdout}")

        root, d = unit(base)
        (root / "eso/bin/apps/pc").unlink()
        r = run(root, "enable")
        check(r.returncode == 2 and "REFUSED" in r.stdout, f"no pc: {r.stdout}")
        r = run(root, "bogus")
        check(r.returncode == 2, "bad mode")
    print("PASS wlan-coding: status off/on, enable writes the 3 M.I.B. values + commit, already on unchanged, "
          "write failure and no read-back FAILED, no pc REFUSED")


if __name__ == "__main__":
    sys.exit(main())
