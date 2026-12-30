#!/usr/bin/env python3
"""0.7.4: P1502 accepts its known FEC-patched factory SI and warns at install.

    test_si_patched.py P1502_CARD EXPORT_DIR STOCK_SI

EXPORT_DIR is a P1502 firmware export (flat files: btstack, dio_manager,
smartphone_integrator, libairplay.so, lsd.sh, lsd.jxe, libnvss_video.so ...)
whose smartphone_integrator is the patched one (factory_si_known_patched_sha256);
STOCK_SI is the stock P1502 smartphone_integrator (factory_si_sha256).

Stock SI: install, no warning. Patched SI: install with the warning, the
wireless SI is still the region SI, the wired copy and the SD backup keep the
user's patched file, Restore stock puts it back. An unknown SI is refused.
"""
import argparse
import hashlib
from pathlib import Path
import shutil
import tempfile

from test_combined import prepare
from test_upgrade_layout import run, stock

NOTE = "WARNING: this smartphone_integrator is not the stock file."


def fixture(export, si, work):
    firmware, stock_dir = work / "firmware", work / "stock"
    for rel, name in (("app50/files/eso/hmi/lsd/lsd.sh", "lsd.sh"),
                      ("app50/files/armle/lib/libnvss_video.so", "libnvss_video.so"),
                      ("mifs50/files/ifs/lsd.jxe", "lsd.jxe")):
        (firmware / rel).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(export / name, firmware / rel)
    stock_dir.mkdir()
    for name in ("btstack", "dio_manager", "libairplay.so"):
        shutil.copyfile(export / name, stock_dir / name)
    shutil.copyfile(si, stock_dir / "smartphone_integrator")
    return firmware, stock_dir


def scenario(card, export, si, work, expect):
    firmware, stock_dir = fixture(export, si, work)
    sd, unit, originals, environment = prepare(card, firmware, stock_dir, work, "PCM4_CarPlay")
    etc_stock = {p.name: p.read_bytes() for p in (sd / "pcm4-wireless/saved-pf/stock").iterdir()}
    if expect == "refused":
        run(sd, environment, "install", error="firmware identity differs")
        return
    output = run(sd, environment, "install", ("STEP 1 OF 2 DONE",))
    assert (NOTE in output) == (expect == "warned"), output
    root = unit / "mnt/app/root/pcm4-wireless"
    assert (root / "wired/smartphone_integrator").read_bytes() == si.read_bytes()
    assert (root / "wireless/smartphone_integrator").read_bytes() == \
        (sd / "pcm4-wireless/wireless/smartphone_integrator").read_bytes()
    backups = list((sd / "pcm4ac-kit/backups").glob("*/wireless/smartphone_integrator"))
    assert backups and all(b.read_bytes() == si.read_bytes() for b in backups), backups
    run(sd, environment, "restore", ("DONE: CarPlay files are back to stock.",))
    stock(unit, originals, etc_stock)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("card", type=Path)
    parser.add_argument("export", type=Path)
    parser.add_argument("stock_si", type=Path)
    args = parser.parse_args()
    patched = args.export / "smartphone_integrator"
    assert hashlib.sha256(patched.read_bytes()).hexdigest() != hashlib.sha256(args.stock_si.read_bytes()).hexdigest()
    with tempfile.TemporaryDirectory(prefix="pcm4ac-si-") as temporary:
        work = Path(temporary)
        scenario(args.card, args.export, args.stock_si, work / "stock", "quiet")
        print("stock P1502 SI: installed without the warning, restored:ok")
        scenario(args.card, args.export, patched, work / "patched", "warned")
        print("FEC-patched P1502 SI: installed with the warning, wired copy and SD backup keep it, restored:ok")
        unknown = work / "unknown_si"
        data = bytearray(patched.read_bytes())
        data[-1] ^= 1
        unknown.write_bytes(bytes(data))
        scenario(args.card, args.export, unknown, work / "unknown", "refused")
        print("unknown SI: refused:ok")
    print("PASS: P1502 known FEC-patched SI")


if __name__ == "__main__":
    main()
