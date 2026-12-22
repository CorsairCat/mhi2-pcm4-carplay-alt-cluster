#!/usr/bin/env python3
"""Derive the CN P1502 / MU1502 region base card from the US MU1476 base card.

    derive_p1502_base.py US_BASE.zip US_STOCK_SI P1502_SI P1502_DIO OUTPUT.zip

MHI2_CN_POG11_P1502 / MU1502 (5.51.6.SR5, the same framework as US K5186_1)
runs the US binaries: libairplay, libnvss_video, libnvmedia_audio, mm-ipod, the
iAP2 driver and client, the PF profiles and lsd.sh are byte-identical to
MU1476; smartphone_integrator and dio_manager differ from the US files only in
their build-information block (date, build host, changelist), and the wired HMI
classes the add-on patches are identical. So the region base card is the US
one with the firmware's own files:
  - the SI image: the US SIHX ABI 3 patch moved onto the P1502 stock SI (the
    patch must keep 64 bytes away from every firmware difference, which must
    all lie in the build-information block);
  - stock dio_manager (wireless payload) and wired dio_manager
    (tools/prepare_pcm4_loader.py on the P1502 stock, stage6/stage7 full);
  - every installer, manifest and registry line that names them;
  - factory.sha256, the menu and README texts.
btstack is region-built (regions/cn-p1502-mu1502.conf). Every input is pinned.
"""
import argparse
import hashlib
import sys
from pathlib import Path

from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from combine_cn import checked_card
from package import HERE, PROFILES, digest
from refresh_qnx_shell import update_payload_manifest

sys.path.insert(0, str(HERE.parent / "tools"))
from prepare_pcm4_loader import patch as wired_dio_patch  # noqa: E402

US_BASE = "1998323e462292b5853927548d153fc10e19036aa371f1c6b746aa7122b1fa1f"
US_SI_STOCK = "0d3377ccef509d96f206be1d22c4193f71b1a41af6b1cc0143cca8d67f625915"
US_SI_IMAGE = "3d8a3977fa1fb60213fb40728dac3bf6ab7c28ec01b097ae83ceee8d69cd0278"
P1502_FACTORY = {
    "eso/bin/apps/btstack": "09fe354ba71b10835cd38d6739525f4219111c7a453f0aadfe07b4f7fd934836",
    "eso/bin/apps/smartphone_integrator": "8578e388233871f41e6d54d2965a5bda1567bbd21af6edb041b9f61500f32e7e",
    "eso/lib/libairplay.so": "bd0fff7f7345d58493611d637bd6bce6362ca01d3b44c5be1e320c4f5c9c3c9c",
}
P1502_STOCK_DIO = "68d4ba4758b0b94cbd1a8ddee5374d64fe87fdd6cf00f44ccb52891ea78083e9"
WIRED_PATHS = ("pcm4-tests/stage6/full/dio_manager", "pcm4-tests/stage7/full/dio_manager")
# Files that name the stock and/or wired dio_manager by sha256.
DIO_TEXTS = (
    "pcm4-tests/stage6/full/install.sh", "pcm4-tests/stage7/full/install.sh",
    "pcm4-tests/integration/install.sh", "pcm4-tests/stage6/complete.sh",
    "pcm4-tests/stage6/full/manifest", "pcm4-tests/stage7/full/manifest",
    "pcm4-tests/stage6/known-variants.manifest",
)
MENU = "esd/Launcher-sda0.esd"
PREFIX = "pcm4-wireless/"


def runs(a, b):
    out, i, n = [], 0, min(len(a), len(b))
    while i < n:
        if a[i] != b[i]:
            j = i
            while j < n and a[j] != b[j]:
                j += 1
            out.append((i, j))
            i = j
        else:
            i += 1
    return out


def build_info_only(us, p1502, label):
    """Every difference lies between DATE= and TCID= of one build-information block."""
    if len(us) != len(p1502):
        raise ValueError(f"{label}: sizes differ")
    diffs = runs(us, p1502)
    start = us.find(b"\nDATE=")
    if not diffs or start < 0 or us.find(b"\nDATE=", start + 1) >= 0:
        raise ValueError(f"{label}: expected one build-information block")
    end = us.find(b"\nTCID=", start)
    if end < 0 or end - start > 512 or any(a < start or b > end for a, b in diffs):
        raise ValueError(f"{label}: differs outside the build-information block")
    return diffs


def si_image(us_stock, us_image, p1502_stock):
    if digest(us_stock) != US_SI_STOCK or digest(us_image) != US_SI_IMAGE:
        raise ValueError("Not the US stock SI and US SI image.")
    if digest(p1502_stock) != P1502_FACTORY["eso/bin/apps/smartphone_integrator"]:
        raise ValueError("Not the P1502 stock SI.")
    firmware = build_info_only(us_stock, p1502_stock, "smartphone_integrator")
    patch = runs(us_stock, us_image)
    near = {i + k for a, b in firmware for i in range(a, b) for k in range(-64, 65)}
    if any(i in near for a, b in patch for i in range(a, b)):
        raise ValueError("The SI patch is near a firmware difference.")
    out = bytearray(us_image)
    for a, b in firmware:
        out[a:b] = p1502_stock[a:b]
    out = bytes(out)
    if runs(p1502_stock, out) != patch or out[len(p1502_stock):] != us_image[len(us_stock):]:
        raise ValueError("The moved SI patch differs from the US one.")
    return out


README = """# CN P1502 MU1502 Full R2 saved-firewall trial

Use this card on PCM4 `MHI2_CN_POG11_P1502` / MU1502 with the exact stock
or supported Alt Screen DIO binary. If an earlier wireless trial is staged,
use its **Reset to Working Wired CarPlay** action and restart PCM first.

This firmware runs the US MU1476 CarPlay, AirPlay, iAP2 and firewall files
byte for byte; its smartphone_integrator and dio_manager differ from the US
ones only in their build date and build host strings. The card carries the
US build with this firmware's own SI image, dio_manager and Bluetooth stack.

1. Extract the ZIP to SD1. In **PCM4_CN_CarPlay**, run **Verify SD1 writes**
   and **Back up CarPlay recovery files**. The card also includes the wired
   Alt Screen install and stock CarPlay restore actions.
2. Select **Test Wireless CarPlay** and restart PCM. Test verifies, backs up,
   and stages all four firewall profiles before restart. PCM's own firewall
   loader applies them on the next boot. Wireless verification retries once
   if the live rules are empty or still show the stock profile.
3. With USB unplugged, pair the iPhone and confirm a wireless CarPlay session.
   If discovery stalls, run **Collect Wireless Evidence** in the same boot.
   Logs and the GEM-time firewall readback are under `pcm4-tests/logs/` on SD1.
4. During a successful trial boot, select **Install Wireless CarPlay** and
   check **Wireless Install status**. Install requires an accepted session
   and verified live rules before enabling future wireless boots.
5. Select **Reset to Working Wired CarPlay** and restart to restore the wired
   service files and all four factory firewall profiles. **Restore factory CN
   firewall** is available for firewall-only recovery, followed by restart.

The one-boot trial can expire while leaving the saved firewall changes in
place. The added rules allow selected CarPlay traffic from IPv4 devices on the
`uap0` hotspot subnet. The factory blacklist and subnet checks still apply.

After HMI startup, this build starts local CarPlay discovery immediately
if the PCM reports no internet uplink. The runtime log records
`no car uplink at startup; proceeding on 0x8022` when it takes this path.
The car's internet sharing setting is preserved.
"""


def replace_once(data, old, new, label):
    if data.count(old) != 1:
        raise ValueError(f"{label}: expected one {old[:40]!r}")
    return data.replace(old, new)


def derive(us_base, us_si_stock, p1502_si, p1502_dio, output):
    if digest(us_base.read_bytes()) != US_BASE:
        raise ValueError("Not the pinned US base card.")
    files = checked_card(us_base)
    us_factory, us_stock_dio, us_wired_dio, _ = PROFILES["us-mu1476"]
    expected = {f"{s}  {n}" for n, s in us_factory.items()} | {
        f"{us_stock_dio}  eso/bin/apps/dio_manager  {us_wired_dio}"}
    if set(files[PREFIX + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("The base card is not the US MU1476 card.")

    stock_dio = p1502_dio.read_bytes()
    if digest(stock_dio) != P1502_STOCK_DIO:
        raise ValueError("Not the P1502 stock dio_manager.")
    us_stock_dio_data = files[PREFIX + "wireless/dio_manager"][0]
    build_info_only(us_stock_dio_data, stock_dio, "dio_manager")
    wired = wired_dio_patch(stock_dio)
    for name in WIRED_PATHS:
        if digest(files[name][0]) != us_wired_dio:
            raise ValueError(f"{name}: not the US wired dio_manager.")
        if runs(files[name][0], wired) != runs(us_stock_dio_data, stock_dio):
            raise ValueError("The P1502 wired dio_manager differs from the US one beyond the firmware.")
        files[name] = (wired, files[name][1])
    wired_digest = digest(wired)

    si = si_image(us_si_stock.read_bytes(), files[PREFIX + "wireless/smartphone_integrator"][0],
                  p1502_si.read_bytes())
    files[PREFIX + "wireless/smartphone_integrator"] = (si, files[PREFIX + "wireless/smartphone_integrator"][1])
    files[PREFIX + "wireless/dio_manager"] = (stock_dio, files[PREFIX + "wireless/dio_manager"][1])
    update_payload_manifest(files)
    factory = "".join(f"{P1502_FACTORY[n]}  {n}\n" for n in us_factory) + \
        f"{P1502_STOCK_DIO}  eso/bin/apps/dio_manager  {wired_digest}\n"
    files[PREFIX + "factory.sha256"] = (factory.encode(), files[PREFIX + "factory.sha256"][1])

    for name in DIO_TEXTS:
        data, mode = files[name]
        if us_stock_dio.encode() not in data and us_wired_dio.encode() not in data:
            raise ValueError(f"{name}: names no dio_manager")
        data = data.replace(us_stock_dio.encode(), P1502_STOCK_DIO.encode())
        data = data.replace(us_wired_dio.encode(), wired_digest.encode())
        files[name] = (data, mode)
    for page in ("pcm4-tests/stage6/full/", "pcm4-tests/stage7/full/"):
        sums = page + "SHA256SUMS"
        rows = files[sums][0].decode().splitlines()
        names = [row.split("  ", 1)[1] for row in rows]
        files[sums] = ("".join(f"{digest(files[page + n][0])}  {n}\n" for n in names).encode(), files[sums][1])

    menu, mode = files[MENU]
    menu = replace_once(menu, b"screen PCM4_US_CarPlay main\r\n", b"screen PCM4_CN_CarPlay main\r\n", MENU)
    menu = replace_once(menu, b'    label "Restore factory US firewall"\r\n',
                        b'    label "Restore factory CN firewall"\r\n', MENU)
    files[MENU] = (menu, mode)
    files["README.md"] = (README.encode(), files["README.md"][1])
    install, mode = files["README-INSTALL.md"]
    files["README-INSTALL.md"] = (replace_once(install, b"changes on MU1476;", b"changes on MU1502;",
                                               "README-INSTALL.md"), mode)

    leftovers = [n for n, (d, _) in files.items()
                 if n != "pcm4-tests/stage6/known-variants.manifest"
                 and (us_stock_dio.encode() in d or us_wired_dio.encode() in d or US_SI_IMAGE.encode() in d)]
    if leftovers:
        raise ValueError(f"US dio_manager or SI image still named in {leftovers}")
    # Not gated here: like the US base card, its older scripts are replaced
    # by package_region.py, which gates the finished card.
    files["SHA256SUMS"] = ("".join(f"{digest(d)}  {n}\n" for n, (d, _) in sorted(files.items())).encode(),
                           0o100644 << 16)
    with ZipFile(output, "x", compression=ZIP_DEFLATED) as archive:
        for name, (data, mode) in sorted(files.items()):
            entry = ZipInfo(name)
            entry.create_system = 3
            entry.external_attr = mode
            archive.writestr(entry, data, compress_type=ZIP_DEFLATED)
    checked_card(output)
    print(hashlib.sha256(output.read_bytes()).hexdigest(), output)
    print("wired dio_manager", wired_digest)
    print("SI image", digest(si))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("us_base", "us_si_stock", "p1502_si", "p1502_dio", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    if args.output.exists():
        raise SystemExit("Refusing existing output")
    derive(args.us_base, args.us_si_stock, args.p1502_si, args.p1502_dio, args.output)
