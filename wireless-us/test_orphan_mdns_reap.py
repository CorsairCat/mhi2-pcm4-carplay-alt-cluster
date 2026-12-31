#!/usr/bin/env python3
"""Host tests for runtime.sh reap_orphan_mdns() and shell_gate compliance."""
import pathlib
import re
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from card_parts import shell_gate  # noqa: E402


def extract_reap_fn():
    text = (HERE / "runtime.sh").read_text()
    m = re.search(r"^reap_orphan_mdns\(\) \{.*?^\}\n", text, re.S | re.M)
    assert m, "reap_orphan_mdns() not found in runtime.sh"
    return m.group(0)


def main():
    for name in ("runtime.sh", "collect-evidence.sh"):
        shell_gate(name, (HERE / name).read_bytes())
    print("shell_gate on runtime.sh and collect-evidence.sh:ok")

    fn = extract_reap_fn()
    with tempfile.TemporaryDirectory() as td:
        p = pathlib.Path(td)
        bin_dir = p / "bin"
        bin_dir.mkdir()
        (p / "ram").mkdir()
        (p / "state").mkdir()

        # Match exact QNX `pidin -p mdnsd -f aen` format observed on PCM4.
        (bin_dir / "pidin").write_text(
            "#!/bin/sh\n"
            "cat <<'EOF'\n"
            "     pid    ppid name \n"
            " 8015997       1 mnt/app/armle/usr/sbin/mdnsd  \n"
            " 8994935 4497522 mnt/app/armle/usr/sbin/mdnsd  \n"
            "EOF\n"
        )
        (bin_dir / "pidin").chmod(0o755)

        (bin_dir / "ifconfig").write_text(
            f'#!/bin/sh\nif [ "$1" = "carplay0" ] && [ -f "{p}/carplay0.up" ]; then exit 0; fi\nexit 1\n'
        )
        (bin_dir / "ifconfig").chmod(0o755)

        script = p / "run.sh"
        script.write_text(
            f"""#!/bin/sh
set -eu
PATH="{bin_dir}:$PATH"
ram="{p}/ram"
state="{p}/state"
log="$ram/runtime.log"
child=4497522
kill() {{ echo "KILL $*" >> "{p}/kills.log"; }}
{fn}

# 1. carplay0 still present (wired active) -> untouched
: > "{p}/carplay0.up"
reap_orphan_mdns
[ ! -f "{p}/kills.log" ]

# 2. carplay0 gone + idle -> SIGKILL orphan, SIGTERM managed
rm -f "{p}/carplay0.up"
reap_orphan_mdns
grep -x 'KILL -KILL 8015997' "{p}/kills.log"
grep -x 'KILL -TERM 8994935' "{p}/kills.log"
grep -q 'restarting managed mdnsd (8994935)' "$log"

# 3. carplay0 gone + active wireless media -> SIGKILL orphan only, managed kept
rm -f "{p}/kills.log"
: > "$ram/session.media"
reap_orphan_mdns
grep -x 'KILL -KILL 8015997' "{p}/kills.log"
! grep -q '8994935' "{p}/kills.log"
grep -q 'keeping active managed mdnsd' "$log"

# 4. Kill switch disables reaping completely
rm -f "{p}/kills.log" "$ram/session.media"
: > "$state/mdns-orphan-reap.disabled"
reap_orphan_mdns
[ ! -f "{p}/kills.log" ]
"""
        )
        res = subprocess.run(["sh", str(script)], capture_output=True, text=True)
        if res.returncode != 0:
            print(res.stdout, res.stderr, file=sys.stderr)
            return res.returncode
    print("reap_orphan_mdns cases (wired up, idle reap, active media keep, disabled):ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
