"""Builds the insert-to-run recovery card and its rehearsal card.

Inserting the card starts the recovery with no GEM and no screen:
  Swdlautorun.txt  -> the unit's SWDL AutoRun starts an update from the card
  metainfo2.txt    -> M.I.B. Launcher metainfo (no firmware modules, only a
                      FinalScript, signature and variant checks skipped)
  Launcher/final/finalScript.sh (checksum-pinned, unchanged)
                   -> Launcher/stuff.sh (ours) -> pcm4-wireless/recover.sh --wait
recover.sh renames Swdlautorun.txt to _Swdlautorun.txt first, so the card runs
once. The one-row GEM screen stays on the card as a manual fallback.

The M.I.B. files are not in this repository: pass the folder of an M.I.B.
card (it must hold metainfo2.txt and Launcher/final/, Launcher/version/).

Usage: build_autorun_recover.py BASE.zip MIB_DIR RECOVER.SH OUTDIR
  BASE.zip  a CN K0816 wireless card (pcm4-wireless/ and pcm4-tests/)
"""
import hashlib
import os
import sys
import zipfile

FINAL_SHA1 = "ba391875e14a8794b683cc02556990fcb555fe08"  # pinned in metainfo2.txt
MIB_FILES = [
    "metainfo2.txt",
    "Launcher/final/finalScript.sh",
    "Launcher/final/hashes.txt",
    "Launcher/final/DONT_TOUCH_THIS_FOLDER",
    "Launcher/version/MIB",
    "Launcher/version/DONT_TOUCH_THIS_FOLDER",
]
SCREEN = "=>PCM4_RECOVER<="
REHEARSAL_KEEP = ("pcm4-wireless/qnx-tools.sh", "pcm4-tests/pcm4tools.exe")

STUFF = """#!/bin/ksh
# PCM4 insert-to-run recovery. Started by the update that Swdlautorun.txt
# triggers: metainfo2.txt FinalScript -> finalScript.sh -> this file.
#   $1 hardware, $2 the medium the update runs from
echo "[pcm4] autorun @MODE@ on medium ${2-}"
card=
for d in "${2-}" "/net/mmx${2-}" /net/mmx/fs/sda0 /net/mmx/fs/sdb0 /fs/sda0 /fs/sdb0; do
    if [ -f "$d/pcm4-wireless/autorun.id" ] && [ -f "$d/pcm4-wireless/recover.sh" ]; then
        card=$d
        break
    fi
done
if [ -z "$card" ]; then
    echo "[pcm4] recovery card files not found"
    exit 0
fi
echo "[pcm4] card at $card"
/bin/sh "$card/pcm4-wireless/recover.sh" @MODE@ --wait
echo "[pcm4] autorun finished"
"""


def esd(label):
    return "\n".join([
        "# PCM4 recovery card: manual fallback when inserting the card did not run it.",
        f"screen {SCREEN} main", "",
        "script",
        '    value sys 1 0x0100 "/net/mmx/fs/sda0/esd/scripts/pcm4-recover.sh"',
        f'    label "{label}"', ""]).encode()


def add(dst, sums, name, data, mode=0o100755):
    zi = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
    zi.external_attr = mode << 16
    dst.writestr(zi, data, zipfile.ZIP_DEFLATED)
    sums[name] = hashlib.sha256(data).hexdigest()


def build(base, mib, recover, out, rehearse):
    mode = "rehearse" if rehearse else "recover"
    arg = " rehearse" if rehearse else ""
    label = "Rehearsal - changes nothing" if rehearse else "Recover - save logs and restore stock"
    sums = {}
    with zipfile.ZipFile(base) as src, zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as dst:
        for info in src.infolist():
            name = info.filename
            if name.endswith("/") or name.startswith("esd/"):
                continue
            if name in ("SHA256SUMS", "README-INSTALL.md", "README.md"):
                continue
            if rehearse and name not in REHEARSAL_KEEP:
                continue
            data = src.read(name)
            zi = zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0))
            zi.external_attr = info.external_attr
            dst.writestr(zi, data, zipfile.ZIP_DEFLATED)
            sums[name] = hashlib.sha256(data).hexdigest()
        for name, data in mib.items():
            add(dst, sums, name, data, 0o100644 if not name.endswith(".sh") else 0o100755)
        add(dst, sums, "Swdlautorun.txt", b"", 0o100644)
        add(dst, sums, "Launcher/stuff.sh", STUFF.replace("@MODE@", mode).encode())
        add(dst, sums, "pcm4-wireless/autorun.id", f"pcm4 autorun {mode}\n".encode(), 0o100644)
        add(dst, sums, "pcm4-wireless/recover.sh", recover)
        add(dst, sums, "esd/Launcher-sda0.esd", esd(label), 0o100644)
        add(dst, sums, "esd/scripts/pcm4-recover.sh",
            f'#!/bin/sh\nexec /bin/sh "/net/mmx/fs/sda0/pcm4-wireless/recover.sh"{arg}\n'.encode())
        text = "".join(f"{sums[n]}  {n}\n" for n in sorted(sums))
        add(dst, sums, "SHA256SUMS", text.encode(), 0o100644)


def main():
    base, mib_dir, recover_path, outdir = sys.argv[1:5]
    mib = {}
    for name in MIB_FILES:
        with open(os.path.join(mib_dir, name), "rb") as f:
            mib[name] = f.read()
    if hashlib.sha1(mib["Launcher/final/finalScript.sh"]).hexdigest() != FINAL_SHA1:
        sys.exit("finalScript.sh does not match the checksum metainfo2.txt pins")
    if b'FinalScript = "./Launcher/final/finalScript.sh"' not in mib["metainfo2.txt"]:
        sys.exit("metainfo2.txt has no M.I.B. FinalScript entry")
    with open(recover_path, "rb") as f:
        recover = f.read()
    build(base, mib, recover, f"{outdir}/pcm4-cn-k0816-mu0815-autorun-recovery-sd.zip", False)
    build(base, mib, recover, f"{outdir}/pcm4-autorun-recovery-rehearsal-sd.zip", True)


main()
