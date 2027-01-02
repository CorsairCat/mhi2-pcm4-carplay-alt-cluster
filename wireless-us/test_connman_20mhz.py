#!/usr/bin/env python3
"""0.8.5-rc6: the 20 MHz connectionmanager patch.

Usage: test_connman_20mhz.py STOCK_DIR
STOCK_DIR holds <mu>/connectionmanager for the nine profiles. For the three
40 MHz builds the patcher must give the pinned copies (shared.conf and
manage.sh), and the written config, read with uaputl's line rules (leading
blanks skipped, '#' lines skipped), must set the channel without a mode and
HTCapInfo 0x012c. The six 20 MHz builds must be refused.
"""
import hashlib
import importlib.util
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location(
    "connman_20mhz_patcher", HERE.parent / "gpl-source/patchers/connman_20mhz_patcher.py")
patcher = importlib.util.module_from_spec(spec)
spec.loader.exec_module(patcher)

FORTY = {"mu0815": "040b5370", "mu0816": "5995c1bb", "mu0818": "1a0d8fcf"}
TWENTY = ("mu1022", "mu1101", "mu1302", "mu1394", "mu1476", "mu1502")


def uaputl_lines(text):
    """uaputl config_get_line(): skip leading blanks, '#' and empty lines; cut at '#'."""
    out = []
    for line in text.split("\n"):
        line = line.lstrip(" \t\r")
        if not line or line.startswith("#"):
            continue
        out.append(line.split("#", 1)[0].rstrip(" \n"))
    return out


def main():
    stock_dir = Path(sys.argv[1])
    shared = (HERE / "regions/shared.conf").read_text()
    manage = (HERE / "manage.sh").read_text()
    for mu, short in FORTY.items():
        stock = (stock_dir / mu / "connectionmanager").read_bytes()
        out = patcher.patch(stock)
        digest = hashlib.sha256(out).hexdigest()
        assert f"connman_{short}_sha256={digest}" in shared, (mu, digest)
        assert f"{hashlib.sha256(stock).hexdigest()}:{digest}" in manage, (mu, digest)
        assert len(out) == len(stock) and sum(a != b for a, b in zip(out, stock)) <= 10
        start = out.index(b"Channel=%u")
        fmt = out[start:out.index(b"\0", start)].decode()
        for mode in ("2", "4", "0", ""):
            lines = uaputl_lines(fmt.replace("%u", "1", 1).replace("%s", mode, 1))
            assert lines[0] == "Channel=1", lines
            assert lines[1].startswith("TxPowerLevel="), lines
        assert b" HTCapInfo=0x012c\n" in out and b"0x116e" not in out
        assert re.search(rb"HTCapInfo=0x012c", out)
        print(f"{mu} {short}: pinned 20 MHz copy, Channel without mode, HTCapInfo 0x012c:ok")
    for mu in TWENTY:
        stock = (stock_dir / mu / "connectionmanager").read_bytes()
        assert b" HTCapInfo=0x12c\n" in stock
        try:
            patcher.patch(stock)
        except ValueError:
            print(f"{mu}: already 20 MHz, patcher refuses:ok")
        else:
            raise AssertionError(f"{mu} was patched")
    print("PASS: connectionmanager 20 MHz patch")


if __name__ == "__main__":
    main()
