#!/usr/bin/env python3
"""0.8.4-rc1 wireless mDNS responder (pcm4ac-mdnsd), run with sh.

- runtime.sh: with pcm4ac-mdnsd installed it makes /var/run/mdnsw (0755 even
  under umask 077) and exports CP_MDNS_BINARY, CP_MDNS_RUN_DIR and
  DNSSD_UDS_PATH; without it nothing changes.
- carplay-child.sh: only the wireless receiver gets DNSSD_UDS_PATH; the wired
  receiver runs stock with no preload and no DNSSD_UDS_PATH.
- mdnsd_wireless_patcher.py (PCM4_STOCK_MDNSD = the stock mdnsd, skipped if
  unset): reproduces the pinned pcm4ac-mdnsd, changes only the intended bytes
  and refuses a different input.
"""
import hashlib
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
PATCHER = os.path.join(REPO, "gpl-source", "patchers", "mdnsd_wireless_patcher.py")


def shared_conf():
    conf = {}
    for line in open(os.path.join(HERE, "regions", "shared.conf")):
        if "=" in line and not line.startswith("#"):
            k, v = line.rstrip("\n").split("=", 1)
            conf[k] = v
    return conf


def runtime_block():
    text = open(os.path.join(HERE, "runtime.sh")).read()
    m = re.search(r'^if \[ -f "\$root/pcm4ac-mdnsd" \]; then\n.*?^fi\n', text, re.S | re.M)
    assert m, "pcm4ac-mdnsd block not found in runtime.sh"
    return m.group(0)


def run_runtime_block(with_binary):
    with tempfile.TemporaryDirectory() as unit:
        root = os.path.join(unit, "root")
        os.mkdir(root)
        if with_binary:
            open(os.path.join(root, "pcm4ac-mdnsd"), "w").close()
        script = (
            "set -eu\numask 077\n"
            f"prefix={unit}\nroot={root}\nlabel=MU1101\n"
            f"{runtime_block()}"
            'echo "B=${CP_MDNS_BINARY:-} D=${CP_MDNS_RUN_DIR:-} U=${DNSSD_UDS_PATH:-}"\n'
        )
        env = {k: v for k, v in os.environ.items() if not k.startswith(("CP_MDNS", "DNSSD"))}
        result = subprocess.run(["sh", "-c", script], env=env, capture_output=True, text=True, timeout=30)
        assert result.returncode == 0, result
        d = os.path.join(unit, "var", "run", "mdnsw")
        mode = os.stat(d).st_mode & 0o777 if os.path.isdir(d) else None
        return result.stdout.replace(unit, "<p>"), mode


def run_child(mode, with_binary):
    with tempfile.TemporaryDirectory() as unit:
        root = os.path.join(unit, "root")
        os.makedirs(os.path.join(root, "wireless"))
        persist = os.path.join(unit, "persist")
        os.mkdir(persist)
        open(os.path.join(persist, "unit.env"), "w").close()
        stub = "#!/bin/sh\necho \"P=${LD_PRELOAD:-} U=${DNSSD_UDS_PATH:-} M=${CP_MDNS_MANAGED:-}\"\n"
        stock = os.path.join(unit, "stock_dio")
        for path in (stock, os.path.join(root, "wireless", "dio_manager")):
            with open(path, "w") as f:
                f.write(stub)
            os.chmod(path, 0o755)
        open(os.path.join(root, "libpcm4-mdns-guard.so"), "w").close()  # a 0.8.2 leftover
        if with_binary:
            open(os.path.join(root, "pcm4ac-mdnsd"), "w").close()
        text = open(os.path.join(HERE, "carplay-child.sh")).read()
        text = (text.replace("/mnt/app/root/pcm4-wireless", root)
                .replace("/mnt/app/eso/bin/apps/dio_manager", stock)
                .replace("/mnt/persist/pcm4-wireless", persist)
                .replace("/tmp/carplay_wrapper.log", os.path.join(unit, "wrapper.log"))
                .replace("/mnt/app/root/pcm4-projection", os.path.join(unit, "projection")))
        script = os.path.join(unit, "carplay-child.sh")
        with open(script, "w") as f:
            f.write(text)
        env = {k: v for k, v in os.environ.items() if not k.startswith(("CP_", "DNSSD", "LD_PRELOAD"))}
        env.update(CARPLAY_DIO_OWNER_MODE=mode, CARPLAY_DIO_OWNER_CLAIMED="1", CP_SI_EPOCH="1",
                   CP_SI_SESSION="1", CP_SI_LINK="wifi", CP_SI_PARENT_PID="1", LD_PRELOAD="/x/inherited.so")
        result = subprocess.run(["sh", script], env=env, capture_output=True, text=True, timeout=30)
        assert result.returncode == 0, result
        return result.stdout.strip().replace(root, "<root>")


def check_patcher(stock_path, conf):
    stock = open(stock_path, "rb").read()
    with tempfile.TemporaryDirectory() as tmp:
        out = os.path.join(tmp, "pcm4ac-mdnsd")
        subprocess.run([sys.executable, "-I", PATCHER, stock_path, out], check=True, capture_output=True)
        data = open(out, "rb").read()
        assert hashlib.sha256(data).hexdigest() == conf["mdnsd_wireless_sha256"], "patched mdnsd differs from the pin"
        base = 0x100000
        allowed = [(0x133CD4 - base, 4), (0x133CE8 - base, 16), (0x15BF74 - base, 22)]
        allowed += [(a - base + 13, 1) for a in (0x163968, 0x163984, 0x16399C, 0x1639B8)]
        changed = [i for i in range(len(stock)) if stock[i] != data[i]]
        assert len(stock) == len(data) and changed, "size changed or nothing patched"
        stray = [hex(i) for i in changed if not any(o <= i < o + n for o, n in allowed)]
        assert not stray, f"unexpected changes at {stray}"
        assert data.count(b"/var/run/mdnsd/") == 0 and data.count(b"/var/run/mdnsw/") == 4
        bad = os.path.join(tmp, "bad")
        with open(bad, "wb") as f:
            f.write(stock[:-1] + bytes([stock[-1] ^ 1]))
        r = subprocess.run([sys.executable, "-I", PATCHER, bad, os.path.join(tmp, "bad.out")],
                           capture_output=True, text=True)
        assert r.returncode != 0 and "unknown mdnsd build" in (r.stderr + r.stdout), r
        assert not os.path.exists(os.path.join(tmp, "bad.out"))
    return len(changed)


def main():
    conf = shared_conf()
    out, mode = run_runtime_block(True)
    assert out == ("MU1101 wireless mDNS responder: pcm4ac-mdnsd (uap0, <p>/var/run/mdnsw/mdnsd).\n"
                   "B=<p>/mnt/app/root/pcm4-wireless/pcm4ac-mdnsd D=<p>/var/run/mdnsw U=<p>/var/run/mdnsw/mdnsd\n"
                   .replace("<p>/mnt/app/root/pcm4-wireless", "<p>/root")), out
    assert mode == 0o755, oct(mode or 0)
    print("runtime.sh exports the wireless responder, run dir 0755:ok")
    out, mode = run_runtime_block(False)
    assert out == "B= D= U=\n" and mode is None, (out, mode)
    print("runtime.sh without pcm4ac-mdnsd changes nothing:ok")

    assert run_child("wired", True) == "P= U= M=", run_child("wired", True)
    print("wired receiver: stock, no preload, stock mDNS socket:ok")
    assert run_child("wireless", True) == "P=<root>/libcarplay_hook.so U=/var/run/mdnsw/mdnsd M=1", \
        run_child("wireless", True)
    assert run_child("wireless", False) == "P=<root>/libcarplay_hook.so U= M=1", run_child("wireless", False)
    print("wireless receiver uses /var/run/mdnsw only with pcm4ac-mdnsd installed:ok")

    stock = os.environ.get("PCM4_STOCK_MDNSD")
    if stock:
        n = check_patcher(stock, conf)
        print(f"patcher reproduces the pin, {n} bytes in the intended places, refuses other input:ok")
    else:
        print("patcher: PCM4_STOCK_MDNSD not set, skipped")
    return 0


if __name__ == "__main__":
    sys.exit(main())
