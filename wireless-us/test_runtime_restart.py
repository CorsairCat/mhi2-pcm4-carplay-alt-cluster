#!/usr/bin/env python3
"""0.8.3 runtime restart (runtime.sh), run with sh; 0.8.4 slow retries.

The supervision loop is cut out of runtime.sh and run against a scratch unit
with a stand-in wireless_runtime that exits with scripted statuses: an
unexpected end restarts it (at most restart_max times in a row), a steady run
resets the count, and a clean end, a held lock, a configuration error or a
stop in progress (resetting, active gone) never restart it.
"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def loop_text():
    text = open(os.path.join(HERE, "runtime.sh")).read()
    m = re.search(r"^restart_max=.*?^done\n", text, re.S | re.M)
    assert m, "restart loop not found in runtime.sh"
    return m.group(0)


FAKE_RUNTIME = """#!/bin/sh
# Stand-in wireless_runtime: launch N reads line N of plan ("<seconds> <status> [resetting|inactive]").
n=$(($(cat "$UNIT/launches" 2>/dev/null || echo 0) + 1))
echo "$n" > "$UNIT/launches"
line=$(sed -n "${n}p" "$UNIT/plan")
[ -n "$line" ] || line="0 1"
set -- $line
sleep "$1"
case "${3:-}" in
    resetting) : > "$UNIT/resetting" ;;
    inactive) rm -f "$UNIT/active" ;;
esac
exit "$2"
"""


def run(plan, steady_polls=300, restarts=3, slow=0):
    with tempfile.TemporaryDirectory() as unit:
        root = os.path.join(unit, "root")
        os.mkdir(root)
        with open(os.path.join(root, "wireless_runtime"), "w") as f:
            f.write(FAKE_RUNTIME)
        os.chmod(os.path.join(root, "wireless_runtime"), 0o755)
        with open(os.path.join(root, "pcm4ac-firewall.sh"), "w") as f:
            f.write("exit 0\n")
        with open(os.path.join(unit, "plan"), "w") as f:
            f.write("".join(f"{p}\n" for p in plan))
        open(os.path.join(unit, "active"), "w").close()
        script = (
            "set -eu\n"
            f"root={root}\nram={unit}\nstate={unit}\nlabel=MU1101\n"
            'running() { [ -f "$ram/active" ] && [ ! -f "$UNIT/resetting" ]; }\n'
            "rotate_log() { :; }\n"
            f"{loop_text()}"
        )
        env = dict(os.environ, UNIT=unit, PCM4_RUNTIME_RESTART_DELAY="0",
                   PCM4_RUNTIME_STEADY_POLLS=str(steady_polls), PCM4_RUNTIME_RESTARTS=str(restarts),
                   PCM4_RUNTIME_SLOW_RESTARTS=str(slow), PCM4_RUNTIME_SLOW_DELAY="0")
        result = subprocess.run(["sh", "-c", script], env=env, capture_output=True, text=True, timeout=120)
        launches = int(open(os.path.join(unit, "launches")).read())
        return result.returncode, launches, result.stdout


def main():
    status, launches, out = run(["0 1"] * 10)
    assert (status, launches) == (1, 4), (status, launches, out)
    assert out.count("restarting it (") == 3 and "not restarted again this boot (3 + 0 restarts)" in out, out
    assert "MU1101 wireless runtime ended (status 1); restarting it (1 of 3)." in out, out
    print("daemon death restarts the runtime at most 3 times:ok")

    # 0.8.4: slow retries after the quick ones (the default is 20, 30 s apart).
    status, launches, out = run(["0 1"] * 10, slow=2)
    assert (status, launches) == (1, 6), (status, launches, out)
    assert out.count("restarting it (") == 3 and out.count("slow retry") == 2, out
    assert "restarting it in 0 s (slow retry 1 of 2)." in out, out
    assert "not restarted again this boot (3 + 2 restarts)" in out, out
    status, launches, out = run(["0 1"] * 4 + ["0 0"], slow=2)
    assert (status, launches) == (0, 5), (status, launches, out)
    print("then slow retries, at most slow_max more:ok")

    status, launches, out = run(["0 1", "0 75"])
    assert (status, launches) == (75, 2), (status, launches, out)
    print("lock held (75) is not restarted:ok")

    status, launches, out = run(["0 1", "0 78"])
    assert (status, launches) == (78, 2), (status, launches, out)
    print("configuration error (78) is not restarted:ok")

    status, launches, out = run(["0 0"])
    assert (status, launches, out) == (0, 1, ""), (status, launches, out)
    print("clean end (0) is not restarted:ok")

    status, launches, out = run(["0 1 resetting"])
    assert (status, launches, out) == (0, 1, ""), (status, launches, out)
    status, launches, out = run(["0 1 inactive"])
    assert (status, launches, out) == (0, 1, ""), (status, launches, out)
    print("no restart while wireless is being stopped:ok")

    status, launches, out = run(["0 143", "0 0"])
    assert (status, launches) == (0, 2) and "status 143" in out, (status, launches, out)
    print("runtime killed by a signal is restarted:ok")

    # Four runs that each stay up two polls reset the count; then three quick
    # deaths use up the restarts: 4 + 3 launches.
    status, launches, out = run(["5 1"] * 4 + ["0 1"] * 10, steady_polls=2)
    assert (status, launches) == (1, 7), (status, launches, out)
    assert out.count("(1 of 3)") == 4 and out.count("(3 of 3)") == 1, out
    print("a steady run resets the restart count:ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
