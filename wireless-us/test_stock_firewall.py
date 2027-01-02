#!/usr/bin/env python3
"""Each profile of a universal card expects the stock firewall files its units ship.

    test_stock_firewall.py UNIVERSAL.zip

The identity rows for /mnt/system/etc/pf*.conf are built from the card's own
saved-pf/stock files, so the other tests (which also take the unit's files from
the card) cannot see a wrong set. 0.8.0-0.8.4-rc2 gave MU1302 MU1101's set and
every MU1302 unit was refused. This pins the set seen on each firmware.
"""
import hashlib
import sys
from zipfile import ZipFile

NAMES = ("pf.conf", "pf.ecm0.conf", "pf.mlan0.conf", "pf.ppp0.conf")
K0816 = ("8f494b26297d127fa87d2b3bd90d2584bc67b61b1b40d521c2f27125b689b460",
         "61240d8e7d4696c5d3f6deab1a851782d9285ad939720e29d4b695fb05709546",
         "a83b8f27e3686b9fdde9656512eb9cfe13311a8c2992ef4ae6f910d08e70ad6e",
         "d4e8c1111a29d69a7541d812e573e5db885136bd1bb9e2f67305bdefb0b3e144")
P1101 = ("d290998923a60d6862461a37008f75e54b7e9f9acf068271c90a723d20961a4b",
         "de90305c6d92a4ab3f04f3c6e726e2f746cf90390681fb5edaf6d288de020f44",
         "16b2e57e53cbc4d86ccc17c69cbf2105f8d590f016042481a27276da1a9f2806",
         "71dcdab5df1321e312c08a540e8417b4e7b917059d26a60336ed7af2416fea5a")
US = ("ced7fda7b7a5ba36a1814afe2e77b5efa73b39ea169e6a011b887a8fc866d898",
      "02fc8647b9b2e58ebdc740b5235db40f0479cdc482b3b298945f7e35b3998d9d",
      "fccd81d51f5feed34eabce4727ea9c95abf3c8dbc088003ebb3ae15863b75914",
      "a2e4ad890a95d4185972ad4517b094a2390bb1a98d158243cc086d12946ed458")
# Source of each row: a unit (car or export) unless noted.
STOCK = {
    "mu0815": K0816,
    "mu0816": K0816,  # not seen on a unit: carried from MU0815
    "mu0818": K0816,
    "mu1022": P1101,
    "mu1101": P1101,
    "mu1302": US,     # two MU1302 units (export 2026-12-30, refused 0.8.0 card 2027-01-01)
    "mu1394": P1101,  # the ER firmware image
    "mu1476": US,
    "mu1502": US,
}


def main(card):
    root = "pcm4-select/profiles/"
    with ZipFile(card) as archive:
        members = set(archive.namelist())
        profiles = sorted({n[len(root):].split("/", 1)[0] for n in members
                           if n.startswith(root) and n.endswith("/identity.manifest")})
        if profiles != sorted(STOCK):
            raise SystemExit(f"FAIL profiles {profiles}")
        for profile, expected in STOCK.items():
            rows = {}
            for line in archive.read(f"{root}{profile}/identity.manifest").decode().splitlines():
                fields = line.split()
                if len(fields) == 3 and fields[1].startswith("/mnt/system/etc/pf"):
                    rows[fields[1].rsplit("/", 1)[1]] = fields[2].split(",")
            for name, value in zip(NAMES, expected):
                saved = f"{root}{profile}/files/pcm4-wireless/saved-pf/stock/{name}"
                actual = hashlib.sha256(archive.read(saved)).hexdigest()
                if actual != value:
                    raise SystemExit(f"FAIL {profile} saved stock {name} {actual[:8]} != {value[:8]}")
                if value not in rows.get(name, ()):
                    raise SystemExit(f"FAIL {profile} identity row for {name} does not accept {value[:8]}")
    print(f"OK stock firewall sets for {len(STOCK)} profiles")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    main(sys.argv[1])
