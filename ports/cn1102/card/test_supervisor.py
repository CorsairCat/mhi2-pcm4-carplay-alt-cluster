"""Exercise scripts from the built cards with a simulated clock, pidin and service."""

import socket
import subprocess
import tempfile
from contextlib import chdir
from pathlib import Path

from build_cards import CN, FULL, OUT, P, W, checked_card, cn_startup_order, view
INSTALL = 'cn1102-v0.8.5-rc3-experimental-universal-sd.zip'
RESTORE = 'cn1102-v0.8.5-rc3-manual-restore-sd.zip'
def require(cond, msg):
    if not cond: raise AssertionError(msg)



def execute(src, d, mode):
    for sub in ["ram", "state", "root", "dev", "tmp"]:
        (d / sub).mkdir()
    for name in [
        "ram/active",
        "state/enabled",
        "ram/filter.applied",
        "dev/ipod0",
        "ram/runtime.log",
    ]:
        (d / name).write_text("1\n")
    for name in ["root/jp15-all", "ram/jp15-ready"]:
        (d / name).write_text("jp971-public-v2\n")
    (d / "tmp/pcm4-smi-callback.log").write_text(
        "15000 dsi connection device=X state=2 method=0x4 valid=1\n"
    )
    (d / "root/saved-readback.sh").write_text("""[ "$1" = monitor ] || exit 3
echo checked >> checks
case "$mode" in
    replug) touch dev/ipod0 ;;
    reject) echo '[JP14] manual pause' >> ram/runtime.log ;;
    pf) touch state/resetting; exit 1 ;;
esac
exit 0
""")
    service = d / "root/wireless_runtime"
    service.write_text(
        '#!/bin/sh\n[ "$1" = "$PWD/root/wireless-daemon" ] && echo launched >> runs\n'
    )
    service.chmod(0o700)
    fixture = """set -eu
ram=$PWD/ram
prefix=$PWD
state=$PWD/state
root=$PWD/root
log=$ram/runtime.log
jp17_restarts=0
n=0
export mode=$1
printf() { exit 94; }
pidin() {
    if [ "$mode" = badtable ]; then echo 'bad'; echo '15|btstack';return;fi
    if [ "$mode" = empty ]; then return;fi
    echo '15 | btstack'; [ "$mode" != idle_noowner ] || return 0; echo '17 | /usr/bin/mm-ipod.stock'; }
sleep(){
    n=$((n+1))
    if [ "$n" = 1 ] && [ "$mode" = preplug ]; then
        echo '17000 np activation session ended
17400 fix CarPlay DSI unavailable
17500 dsi connection device=X state=0 method=0x4 valid=1' >> tmp/pcm4-smi-callback.log
    fi
    if [ "$n" = 3 ]; then
        case "$mode" in again|newend) touch dev/ipod1 ;; tap) touch ram/jp-request ;; esac
    fi
    if [ "$n" = 4 ]; then
        rm -f dev/ipod1 ram/jp-request
        if [ "$mode" = newend ]; then
            echo '22000 np activation session ended
22400 fix CarPlay DSI unavailable
23000 dsi connection device=X state=0 method=0x4 valid=1' >> tmp/pcm4-smi-callback.log
        fi
    fi
    if [ "$n" = 2 ]; then
        rm dev/ipod0
        case "$mode" in
            noowner|idle_noowner) rm ram/jp191-owner ;;
            noloss) rm ram/jp18-control-lost ;;
            bothgone) rm ram/jp191-owner ram/jp18-control-lost ;;
            unowned) echo '11000-123-1' >ram/jp18-control-lost ;;
            foreign) echo '11000-123-1 bt:01:23:45:67:89:AA' >ram/jp191-owner ;;
            hold) echo 'bt:01:23:45:67:89:AB' >ram/jp191-hold ;;
        esac
        [ "$mode" = preplug ] || echo '18000 np activation session ended
18400 fix CarPlay DSI unavailable
19000 dsi connection device=X state=0 method=0x4 valid=1' >> tmp/pcm4-smi-callback.log
    fi
    if [ "$n" -gt 6 ]; then touch state/resetting; fi
}
"""
    fixture += next(line for line in src.splitlines() if line.startswith("running()")) + "\n"
    fixture += src[src.index("# JP17. Failure path") : src.index("# JP17 supervision")]
    fixture += """
case "$mode" in
    captured|foreign|hold|noowner|noloss|bothgone|idle_noowner)
        echo '11000-123-1 bt:01:23:45:67:89:AB' >ram/jp-state
        jp18_lost
        jp191_capture || exit 91
        [ "$jp22_capture" = 1 ] || exit 92
        ;;
esac
"""
    fixture += '\nif jp17_recover;then wait "$child"; fi\n'
    with chdir(d), socket.socket(socket.AF_UNIX) as sock:
        sock.bind("tmp/carplay_si_control.sock")
        out = subprocess.check_output(
            ["sh", "-s", "--", mode], input=fixture, cwd=d, text=True, timeout=9
        )
    checks = (d / "checks").read_text().count("checked") if (d / "checks").exists() else 0
    started = (d / "runs").exists()
    if mode == "captured":
        require("JP22 process status=3" in out, mode)
    if mode in ("badtable", "empty"):
        require("JP22 process status=2" in out, mode)
    if mode in (
        "preplug",
        "again",
        "tap",
        "badtable",
        "empty",
        "foreign",
        "hold",
        "noowner",
        "noloss",
        "bothgone",
        "idle_noowner",
        "unowned",
    ):
        require(not started and not checks and "mask=2 step=3" not in out, (mode, out))
        return dict(started=False, pf_reads=0)
    require(
        "mask=2 step=2" in out
        and "mask=2 step=3" in out
        and started == (mode in ("ok", "newend", "captured")),
        (mode, out),
    )
    require(
        checks == (2 if mode in ("ok", "reject", "newend", "captured") else 1),
        (mode, checks, out),
    )
    return dict(started=started, pf_reads=checks)


def check_reads(script, work):
    fn = script[script.index("jp22_same()") : script.index("jp22_same ||")]
    for mode, first, mismatch, expected in [
        ("monitor", 0, False, 0),
        ("monitor", 1, False, 0),
        ("monitor", 1, True, 1),
        ("monitor", 0, True, 1),
        ("open", 1, False, 1),
        ("monitor", 2, False, 1),
    ]:
        (work / "anchor").write_text("1")
        (work / "filter.applied").write_text("2" if mismatch else "1")
        code = (
            fn
            + """
work=.; ram=.; mode=$1; n=0
files_match() { n=$((n+1)); [ "$n" -gt "$first" ] && cmp -s "$1" "$2"; }
first=$2
jp22_same
"""
        )
        result = subprocess.run(
            ["sh", "-s", "--", mode, str(first)],
            cwd=work,
            input=code,
            text=True,
            capture_output=True,
        )
        require(
            result.returncode == expected
            and ("JP22 verifier" in result.stderr) == (first == 1 and not expected),
            result,
        )


def check_settings(files, work):
    require(files[W + "startup/hmi_startup.json"] == cn_startup_order(), "startup list")
    code = files[W + "pcm4ac-iap2-align.sh"].decode()
    keeper = code[code.index("small_text() {") : code.index("keeper() {")]
    env = """set -eu
state=state
root=root
ram=ram
flags_state=flags
flags_request=request
cal_tmp=missing
car_name_file=unused
say() { :; }
resolve_name() { :; }
"""
    for folder in ["state", "root", "ram"]:
        (work / folder).mkdir()
    (work / "ram/active").touch()
    for request, expected in [
        ("", (0, 1, 1)),
        ("early=1\naggr=0\nwait=15\n", (1, 0, 15)),
        ("", (1, 0, 15)),
        ("early=0\naggr=1\nwait=1\n", (0, 1, 1)),
    ]:
        if request:
            (work / "request").write_text(request)
        subprocess.run(
            ["sh"],
            input=env + keeper + "\nkeep_once\n",
            text=True,
            cwd=work,
            check=True,
        )
        flags = dict(line.split("=") for line in (work / "flags").read_text().splitlines())
        require(tuple(int(flags[k]) for k in ("early", "aggr", "wait")) == expected, flags)
    require(b"startup-before-navi.enabled" in files[FULL + "lsd.sh"], "startup gate")


def verify():
    cases = [
        "ok",
        "reject",
        "replug",
        "pf",
        "preplug",
        "again",
        "newend",
        "tap",
        "captured",
        "foreign",
        "hold",
        "empty",
        "badtable",
        "noowner",
        "noloss",
        "bothgone",
        "idle_noowner",
        "unowned",
    ]
    for name in (INSTALL, RESTORE):
        card = checked_card(OUT / name)
        files = view({k: v[0] for k, v in card.items()}, CN)
        with tempfile.TemporaryDirectory(dir=P / "private") as tmp:
            check_reads(files[W + "saved-readback.sh"].decode(), Path(tmp))
            check_settings(files, Path(tmp))
        for mode in cases:
            with tempfile.TemporaryDirectory(dir=P / "private") as tmp:
                execute(files[W + "runtime.sh"].decode(), Path(tmp), mode)
        print(
            "PASS",
            name,
            len(cases),
            "recovery cases, six readback cases and keeper state",
        )


if __name__ == "__main__":
    verify()
