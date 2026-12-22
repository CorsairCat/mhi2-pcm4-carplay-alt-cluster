#!/usr/bin/env python3
"""0.6.17: wireless identifies with the wired serial; Collect logs compares
interface MACs with CP_DEVICE_ID without recording any address.

1. The real runtime.sh runs against stubs and the stock US iap2.cfg: the daemon
   gets the wired serial (Media_1.0.61.10); with no serial in iap2.cfg it keeps
   the per-unit MHI2Q-<BT MAC> from unit.env; with the A17 legacy switch
   nothing is aligned.
2. The interface block of collect-evidence.sh runs with a fake ifconfig in the
   QNX io-pkt format: order, same/different and no MAC, no address printed.
"""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
US_CFG = HERE.parent / "private/analysis/region-iap2/us-mu1476-iap2.cfg"
UNIT_SERIAL = "MHI2Q-0011223344AA"

STUBS = {
    "wireless_autoconf": f"""[ "$1" = --output ] || exit 2
cat > "$2" <<'ENV'
export CP_SERIAL='{UNIT_SERIAL}'
export CP_DEVICE_ID='00:11:22:33:44:AA'
ENV
""",
    "wireless_runtime": 'exec "$1"\n',
    "wireless-daemon": '''[ "${1-}" = --check-config ] && exit 0
echo "serial=$CP_SERIAL" > "$OUT"
''',
    "pcm4ac-firewall.sh": "exit 0\n",
}


def runtime_serial(cfg_text, legacy=False):
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)
        root = base / "mnt/app/root/pcm4-wireless"
        state = base / "mnt/persist/pcm4-wireless"
        ram = base / "ramdisk/var/run/pcm4-wireless"
        config = base / "etc-eso-production"
        for d in (root, state, ram, config, base / "etc/mm"):
            d.mkdir(parents=True)
        (root / "runtime.sh").write_text((HERE / "runtime.sh").read_text())
        for name, body in STUBS.items():
            (root / name).write_text("#!/bin/sh\n" + body)
            (root / name).chmod(0o755)
        (state / "iap2-motion.disabled").touch()
        if legacy:
            (state / "iap2-identity.legacy").touch()
        (ram / "active").touch()
        (config / "framework.json").write_text("{}\n")
        (config / "dio_manager.json").write_text("{}\n")
        (base / "etc/mm/iap2.cfg").write_text(cfg_text)
        out = base / "daemon-env"
        env = dict(os.environ, PCM4_WIRELESS_ROOT_PREFIX=str(base), OUT=str(out),
                   CP_SI_CONTROL=str(base / "si.sock"), IPL_CONFIG_DIR=str(config),
                   IPL_CONFIG_DIR_DIO_MANAGER=str(config))
        result = subprocess.run(["sh", str(root / "runtime.sh")], env=env, text=True,
                                capture_output=True, timeout=60)
        assert out.exists(), result
        return out.read_text().strip(), result.stdout + result.stderr


IFCONFIG = """lo0: flags=8049<UP,LOOPBACK,RUNNING,MULTICAST> mtu 33192
\tinet 127.0.0.1 netmask 0xff000000
mlan0: flags=8843<UP,BROADCAST,RUNNING,SIMPLEX,MULTICAST> mtu 1500
\taddress: 00:11:22:33:44:ab
uap0: flags=8843<UP,BROADCAST,RUNNING,SIMPLEX,MULTICAST> mtu 1500
\taddress: 00:11:22:33:44:aa
\tinet 10.173.189.1 netmask 0xffffff00 broadcast 10.173.189.255
"""


def interface_block(device_id_line):
    text = (HERE / "collect-evidence.sh").read_text()
    block = re.search(r'^    device_id=\n.*?^    fi\n(?=    for marker)', text, re.S | re.M).group(0)
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)
        bindir = base / "bin"
        bindir.mkdir()
        (bindir / "ifconfig").write_text("#!/bin/sh\ncat <<'EOF'\n" + IFCONFIG + "EOF\n")
        (bindir / "ifconfig").chmod(0o755)
        state = base / "state"
        state.mkdir()
        (state / "unit.env").write_text(f"export CP_SERIAL='x'\n{device_id_line}\n")
        script = f"set -eu\nstate={state}\n{block}"
        env = dict(os.environ, PATH=f"{bindir}:{os.environ['PATH']}")
        return subprocess.run(["sh", "-c", script], env=env, text=True, capture_output=True,
                              check=True).stdout


def main():
    cfg = US_CFG.read_text()
    assert "serial=Media_1.0.61.10" in cfg, "stock US iap2.cfg"
    serial, log = runtime_serial(cfg)
    assert serial == "serial=Media_1.0.61.10", (serial, log)
    assert "CarPlay serial aligned with wired iap2.cfg." in log, log
    print("US: wireless sends the wired serial:ok")

    serial, log = runtime_serial(cfg.replace("serial=Media_1.0.61.10", "serial="))
    assert serial == f"serial={UNIT_SERIAL}", (serial, log)
    assert "has no serial; keeping the per-unit serial" in log, log
    print("empty wired serial keeps the per-unit one:ok")

    serial, _ = runtime_serial(cfg, legacy=True)
    assert serial == f"serial={UNIT_SERIAL}", serial
    print("A17 legacy identity switch untouched:ok")

    out = interface_block("export CP_DEVICE_ID='00:11:22:33:44:AA'")
    assert out.splitlines() == ["1 lo0 no MAC", "2 mlan0 different", "3 uap0 same as CP_DEVICE_ID"], out
    assert not re.search(r"[0-9a-fA-F]{2}(:[0-9a-fA-F]{2}){5}", out) and "10.173" not in out, out
    print("interface order and match, no address recorded:ok")

    assert interface_block("# no id").strip() == "CP_DEVICE_ID unreadable"
    print("missing device id reported:ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
