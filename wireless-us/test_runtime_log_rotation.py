#!/usr/bin/env python3
"""0.6.17 runtime log rotation (runtime.sh rotate_log), run with sh.

The function is cut out of runtime.sh and run against a scratch ramdisk:
below the cap nothing changes; past it the tail moves to runtime.log.1, the
boot summary lines are carried over, and a writer holding the log open with
O_APPEND keeps writing at the new end.
"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def function_text():
    text = open(os.path.join(HERE, "runtime.sh")).read()
    m = re.search(r"^log=\$ram/runtime\.log\n.*?^}\n", text, re.S | re.M)
    assert m, "rotate_log not found in runtime.sh"
    return m.group(0)


def run(ram, cap):
    script = f"set -eu\nram={ram}\n{function_text()}log_max={cap}\nrotate_log || :\n"
    subprocess.run(["sh", "-c", script], check=True)


def main():
    with tempfile.TemporaryDirectory() as ram:
        log = os.path.join(ram, "runtime.log")
        with open(log, "w") as f:
            f.write("Identity: all firmware files match.\nBoot: btstack held 8s.\n")
            for i in range(5000):
                f.write(f"[{i:9d}] line {i}\n")
        size = os.path.getsize(log)

        run(ram, size + 1)
        assert os.path.getsize(log) == size and not os.path.exists(log + ".1"), "rotated below cap"
        print("below cap untouched:ok")

        writer = open(log, "a")  # like the daemon's inherited >> stdout
        run(ram, 1024)
        prev = open(log + ".1").read().splitlines()
        assert len(prev) == 3000 and prev[-1].endswith("line 4999"), "rotated tail"
        print("tail moved to runtime.log.1:ok")
        now = open(log).read().splitlines()
        assert now[0].startswith("Identity: ") and now[1].startswith("Boot: "), now[:3]
        assert now[2].startswith("Runtime log rotated at "), now[2]
        assert len(now) == 3, now
        print("boot summary carried over:ok")

        writer.write("[after] daemon line\n")
        writer.flush()
        data = open(log, "rb").read()
        assert b"\0" not in data and data.endswith(b"[after] daemon line\n"), data[-80:]
        print("appending writer continues at new end:ok")
        writer.close()

        os.remove(log)
        run(ram, 1024)
        assert not os.path.exists(log), "created a missing log"
        print("missing log ignored:ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
