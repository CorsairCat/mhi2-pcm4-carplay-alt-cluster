#!/usr/bin/env python3
"""Give the MU1302 region base card the firewall files MU1302 really ships (0.8.4).

    fix_mu1302_pf.py MU1302_BASE.zip MU1502_BASE.zip OUTPUT.zip

derive_relinked_base.py built the MU1302 base card from the MU1101 one and so
kept MU1101's saved firewall profiles. The first MU1302 unit seen (2027-01-01,
0.8.0 card, refused) matched every MU1302 identity row except the four
/mnt/system/etc/pf*.conf files: its stock files are the MU1476/MU1502 set
(pf.conf ced7fda7, pf.ecm0.conf 02fc8647, pf.mlan0.conf fccd81d5,
pf.ppp0.conf a2e4ad89). This takes saved-pf/stock and saved-pf/modified from
the MU1502 base card (the same CarPlay edit, shifted one line) and rewrites
saved-pf.sha256, payload.sha256 and SHA256SUMS. package_region.py builds the
identity rows from these files. Nothing else in the card changes.
"""
import argparse
import sys
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / "tools"))
from card_zip import checked_card  # noqa: E402
from card_parts import update_payload_manifest  # noqa: E402
from package import digest  # noqa: E402

PREFIX = "pcm4-wireless/"
BASE = "6ded13133f0ae2ad0ca90c4658ae3d0acabce963b89d9af352b7d305b813868a"  # 0.8.0 MU1302 base
DONOR = "6252d57dc0fda1f8a27d72a438da844d7f2f609741563eac9e2672f44be78c7a"  # MU1502 base
# name -> (MU1101 value in the base card, MU1502 value it becomes)
PF = {
    "stock/pf.conf": ("d290998923a60d6862461a37008f75e54b7e9f9acf068271c90a723d20961a4b",
                      "ced7fda7b7a5ba36a1814afe2e77b5efa73b39ea169e6a011b887a8fc866d898"),
    "stock/pf.ecm0.conf": ("de90305c6d92a4ab3f04f3c6e726e2f746cf90390681fb5edaf6d288de020f44",
                           "02fc8647b9b2e58ebdc740b5235db40f0479cdc482b3b298945f7e35b3998d9d"),
    "stock/pf.mlan0.conf": ("16b2e57e53cbc4d86ccc17c69cbf2105f8d590f016042481a27276da1a9f2806",
                            "fccd81d51f5feed34eabce4727ea9c95abf3c8dbc088003ebb3ae15863b75914"),
    "stock/pf.ppp0.conf": ("71dcdab5df1321e312c08a540e8417b4e7b917059d26a60336ed7af2416fea5a",
                           "a2e4ad890a95d4185972ad4517b094a2390bb1a98d158243cc086d12946ed458"),
    "modified/pf.conf": ("25235e653bbec02c9039d3093b54c815cd83af658657c31190ed003a2942e152",
                         "777bcf13b8850de8958dcadbd889253c1249d706ae64efac1968d153062671b1"),
    "modified/pf.ecm0.conf": ("de5ea3bbdec7a943c9cdb0dcde6a8b44abf519449d62f2097b8e45a6e85d1623",
                              "1090670406878e7af6c8418c5ddf9467674593e4f02ac81d32315b2cf9932fca"),
    "modified/pf.mlan0.conf": ("d4158dbdf7647bad91bcf814f4c41f08d2db00ad9f625f91c55fcebfa3545c35",
                               "986d89692a8c44c4bc07fa75884a00dcf5f794a0c58cf1347b6a5bd916be6b7f"),
    "modified/pf.ppp0.conf": ("be3937b72613d26bfa283052fb9ae9c070882d52b9754d3bdb1e88ceeb9fd928",
                              "7da4a012c602cd38f709422326b816951580b3207b20070c9ceff42aac8420d9"),
}
NOTE = """
0.8.4: saved-pf/stock and saved-pf/modified are the MU1502 set
(wireless-us/history/fix_mu1302_pf.py): MU1302 ships the MU1476/MU1502
firewall files, not MU1101's.
"""


def fix(base, donor, output):
    if digest(base.read_bytes()) != BASE or digest(donor.read_bytes()) != DONOR:
        raise ValueError("Not the pinned MU1302 base card or MU1502 donor.")
    files = checked_card(base)
    source = checked_card(donor)
    if source[PREFIX + "saved-pf/pcm4-carplay-pf.conf"][0] != files[PREFIX + "saved-pf/pcm4-carplay-pf.conf"][0]:
        raise ValueError("The saved CarPlay rules differ between the cards.")
    sums = files[PREFIX + "saved-pf.sha256"][0].decode()
    for name, (old, new) in PF.items():
        path = PREFIX + "saved-pf/" + name
        if digest(files[path][0]) != old or digest(source[path][0]) != new:
            raise ValueError(f"{path}: unexpected content.")
        files[path] = (source[path][0], files[path][1])
        row = f"{old}  saved-pf/{name}\n"
        if sums.count(row) != 1:
            raise ValueError(f"saved-pf.sha256 does not list {name} once.")
        sums = sums.replace(row, f"{new}  saved-pf/{name}\n")
    files[PREFIX + "saved-pf.sha256"] = (sums.encode(), files[PREFIX + "saved-pf.sha256"][1])
    update_payload_manifest(files)
    files["README.md"] = (files["README.md"][0] + NOTE.encode(), files["README.md"][1])
    leftovers = [n for n, (d, _) in files.items() if n != "SHA256SUMS" and any(o.encode() in d for o, _ in PF.values())]
    if leftovers:
        raise ValueError(f"MU1101 firewall values still named in {leftovers}")
    files.pop("SHA256SUMS", None)
    files["SHA256SUMS"] = ("".join(f"{digest(d)}  {n}\n" for n, (d, _) in sorted(files.items())).encode(),
                           0o100644 << 16)
    with ZipFile(output, "x", compression=ZIP_DEFLATED) as archive:
        for name, (data, mode) in sorted(files.items()):
            entry = ZipInfo(name)
            entry.create_system = 3
            entry.external_attr = mode
            archive.writestr(entry, data, compress_type=ZIP_DEFLATED)
    checked_card(output)
    print(digest(output.read_bytes()), output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("base", "donor", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    if args.output.exists():
        raise SystemExit("Refusing existing output")
    fix(args.base, args.donor, args.output)
