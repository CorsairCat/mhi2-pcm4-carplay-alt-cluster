#!/usr/bin/env python3
"""0.8.3 CarPlay cleanup overlay (pcm4ac-carplay-cleanup.sh).

The link is laid only over a script with the stock mdnsd slay; while the
runtime named in the marker is alive SI's cleanup skips the stock script,
otherwise the saved stock copy runs. Set PCM4_STOCK_CLEANUP to a real stock
carplay_cleanup.sh (not in the repo) to also check it against the real file.
Every shell found (sh, dash, bash --posix, mksh, ksh) runs the script.
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "pcm4ac-carplay-cleanup.sh")
sys.path.insert(0, HERE)
from card_parts import shell_gate  # noqa: E402

# Shaped like the stock script: a few slays, ending with the mdnsd one. The
# stand-in slay records what it was asked to stop.
SYNTHETIC_STOCK = """#!/bin/sh
slay -f -s SIGTERM -m name dio_manager
slay -f -s SIGTERM -m name mdnsd
"""
FAKE_SLAY = """#!/bin/sh
echo "$*" >> "$UNIT/slayed"
"""


def shells():
    found = []
    for name, argv in (("sh", ["sh"]), ("dash", ["dash"]), ("bash", ["bash", "--posix"]),
                       ("mksh", ["mksh"]), ("ksh", ["ksh"])):
        if shutil.which(argv[0]):
            found.append((name, argv))
    return found


class Unit:
    def __init__(self, shell, stock_text):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        self.shell = shell
        self.root = os.path.join(self.dir, "mnt/app/root/pcm4-wireless")
        self.state = os.path.join(self.dir, "mnt/persist/pcm4-wireless")
        self.target = os.path.join(self.dir, "etc/scripts/carplay_cleanup.sh")
        self.bin = os.path.join(self.dir, "bin")
        for d in (self.root, self.state, os.path.dirname(self.target), self.bin, os.path.join(self.dir, "tmp")):
            os.makedirs(d)
        shutil.copy(SCRIPT, self.root)
        with open(self.target, "w") as f:
            f.write(stock_text)
        with open(os.path.join(self.bin, "slay"), "w") as f:
            f.write(FAKE_SLAY)
        os.chmod(os.path.join(self.bin, "slay"), 0o755)

    def env(self):
        return dict(os.environ, UNIT=self.dir, PCM4_WIRELESS_ROOT_PREFIX=self.dir,
                    PCM4_CLEANUP_LINK="ln -sf", PATH=self.bin + ":" + os.environ["PATH"])

    def run(self, *args, script=None):
        result = subprocess.run(self.shell + [script or os.path.join(self.root, "pcm4ac-carplay-cleanup.sh"), *args],
                                env=self.env(), capture_output=True, text=True, timeout=30)
        return result.returncode, result.stdout + result.stderr

    def cleanup(self):
        """SI's view: run whatever is at the stock path."""
        result = subprocess.run(self.shell + [self.target], env=self.env(), capture_output=True, text=True, timeout=30)
        assert result.returncode == 0, result
        return self.read("slayed"), self.read("tmp/carplay_wrapper.log")

    def read(self, name):
        try:
            return open(os.path.join(self.dir, name)).read()
        except FileNotFoundError:
            return ""

    def marker(self, pid):
        with open(os.path.join(self.dir, "tmp/carplay_mdns_managed"), "w") as f:
            f.write(f"{pid}\n")

    def reset(self):
        for name in ("slayed", "tmp/carplay_wrapper.log"):
            try:
                os.unlink(os.path.join(self.dir, name))
            except FileNotFoundError:
                pass


def dead_pid():
    p = subprocess.Popen(["true"])
    p.wait()
    return p.pid


def check(shell_name, shell, stock_text):
    u = Unit(shell, stock_text)
    status, out = u.run("link")
    assert status == 0 and "overlay active" in out, out
    assert os.path.islink(u.target), "no link over the stock path"
    status, out = u.run("link")
    assert "already active" in out, out

    # A live wireless runtime owns mdnsd: the stock script does not run.
    live = subprocess.Popen(["sleep", "30"])
    try:
        u.marker(live.pid)
        slayed, wlog = u.cleanup()
        assert slayed == "", slayed
        assert f"wireless runtime pid={live.pid} left running" in wlog, wlog
    finally:
        live.kill()
        live.wait()

    for marker in (dead_pid(), "garbage", None):
        u.reset()
        if marker is None:
            os.unlink(os.path.join(u.dir, "tmp/carplay_mdns_managed"))
        else:
            u.marker(marker)
        slayed, wlog = u.cleanup()
        assert "-m name mdnsd" in slayed, (marker, slayed)
        assert wlog == "", wlog
    u.tmp.cleanup()

    # Not the stock shape: left as is.
    u = Unit(shell, "#!/bin/sh\necho custom\n")
    status, out = u.run("link")
    assert "not the known stock script" in out and not os.path.islink(u.target), out
    u.tmp.cleanup()

    # Kill switch.
    u = Unit(shell, stock_text)
    open(os.path.join(u.state, "cleanup-overlay.disabled"), "w").close()
    status, out = u.run("link")
    assert "cleanup-overlay.disabled" in out and not os.path.islink(u.target), out
    u.tmp.cleanup()

    # Link fails: stock kept.
    u = Unit(shell, stock_text)
    env_link = u.env
    u.env = lambda: dict(env_link(), PCM4_CLEANUP_LINK="false")
    status, out = u.run("link")
    assert "link failed" in out and not os.path.islink(u.target), out
    u.tmp.cleanup()
    print(f"{shell_name}: link, skip while owned, stock otherwise, not-stock, disabled, link failure:ok")


def main():
    data = open(SCRIPT, "rb").read()
    shell_gate("pcm4ac-carplay-cleanup.sh", data)
    for word in (b"stop", b"type", b"r"):  # QNX ksh default aliases
        for line in data.splitlines():
            if not line.lstrip().startswith(b"#") and line.split()[:1] == [word]:
                raise SystemExit(f"alias {word!r} used as a command")
    print("unit shell gate (no cmp/date/printf/rmdir/tr, no ksh aliases):ok")
    stocks = [("synthetic", SYNTHETIC_STOCK)]
    real = os.environ.get("PCM4_STOCK_CLEANUP")
    if real:
        stocks.append(("stock", open(real).read()))
    for label, text in stocks:
        for name, argv in shells():
            check(f"{label}/{name}", argv, text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
