#!/usr/bin/env python3
"""Derive the ER K5126_1 / MU1394 region base card from the US MU1476 base card.

    derive_er_base.py US_BASE.zip EU_WIRED_V042.zip ER_SI_IMAGE ER_STOCK_DIO \\
        ER_AIRPLAY_PROFILE ER_EFS50 ER_EFS70 OUTPUT.zip

MHI2_ER_POG11_K5126_1 / MU1394 (5.51.6 SR1) carries the same CarPlay framework
as US MU1476 (5.51.6 SR5): mm-ipod, the iAP2 driver and client and lsd.sh are
byte-identical, and the HMI classes the add-ons patch, hook or link against are
identical. Its smartphone_integrator, dio_manager, libairplay, NvSS, NvMedia,
btstack and PF profiles are relinks of the US code at other addresses, so the
region base card is the US one with this firmware's own files:
  - the SI image (si_wireless_patcher.py MU1394 mode, SIHX ABI 3 cave);
  - stock dio_manager and wired dio_manager (tools/prepare_pcm4_loader.py on
    the ER stock: e9c9429b, the one the EU wired v0.4.x cards ship);
  - the EU wired v0.4.2 renderer (it pins the ER libnvss_video) and wired
    library (the v0.4.2 base package_region.py replaces with the shared one);
  - airplay210.profile (wireless_install.py check-airplay on ER libairplay);
  - the four ER factory PF profiles and their saved-firewall versions;
  - every installer, manifest and registry line that names them, plus every
    EU wired v0.4.x build as a known variant (an installed one is an upgrade);
  - factory.sha256, the menu and README texts.
btstack is region-built (regions/er-k5126-mu1394.conf). Every input is pinned.
"""
import argparse
import hashlib
import json
import sys
from pathlib import Path

from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from combine_cn import checked_card
from derive_p1502_base import US_BASE, US_SI_IMAGE, replace_once
from package import HERE, PROFILES, digest
from package_cn_saved import ATTACH, FENCE
from refresh_qnx_shell import update_payload_manifest

sys.path.insert(0, str(HERE.parent / "tools"))
from prepare_pcm4_loader import patch as wired_dio_patch  # noqa: E402

EU_WIRED = "d6d2687e1b37bceab1c1d124db6ebead1ddca3ebdac6f20bf57b044c710c6838"
ER_FACTORY = {
    "eso/bin/apps/btstack": "cabbefc919b7bec8b6547c0354d50aee19bf70e954d48936e52ebe58025489fa",
    "eso/bin/apps/smartphone_integrator": "c2dc3966a408729ca06599c1030fd4e6f6468232b5dd0ae7808b048075c1da53",
    "eso/lib/libairplay.so": "816f1fa8b333ca091676cea65d405f36adb82ceee5119eb6f8f99538678b527a",
}
ER_STOCK_DIO = "16ce48ead8d6d9f20fd725dd185348189759183881090fe575af3fc261d23eef"
ER_WIRED_DIO = "e9c9429b8020205386254b50fc565cf0ad298e6e04441c3e7caee9d59e40057f"
ER_SI_IMAGE = "b2666b00430462b5ada6af9269576f0ac516301939c9ffbbbfb4592a39baa177"
ER_AIRPLAY_PROFILE = "a0520230366a2694ce251d45c7b51ba2ebb1ba9abe4dd76db5af05505d81eff2"
# ER K5126_1 efs-system 50 image: (offset, length, sha256) and the 70 image
# offset of the same bytes (ecm0 is split into fragments there).
ER_PF = {
    "pf.conf": (0xCF080, 10197, "d290998923a60d6862461a37008f75e54b7e9f9acf068271c90a723d20961a4b", 0xD14C0),
    "pf.ecm0.conf": (0xFC8B0, 10541, "de90305c6d92a4ab3f04f3c6e726e2f746cf90390681fb5edaf6d288de020f44", None),
    "pf.mlan0.conf": (0xEAD38, 11183, "16b2e57e53cbc4d86ccc17c69cbf2105f8d590f016042481a27276da1a9f2806", 0xED580),
    "pf.ppp0.conf": (0xE854C, 10173, "71dcdab5df1321e312c08a540e8417b4e7b917059d26a60336ed7af2416fea5a", 0xEAD80),
}
# EU wired v0.4.2 files the ER card carries in its wired payloads.
EU_FILES = {
    "pcm4-projection-runtime": "d89c3477d2fc3afaba42e11517e3f724047336c229c72c4de78540dffd7e69bf",
    "libpcm4-carplay.so": "abd9991d7420f3e00a25cd6380029e79b18530dd4367110ec7c844c491291daa",
}
US_FILES = {
    "pcm4-projection-runtime": "9cfcc671b903d479307d59f0e68426e20fef7a348d57e6aa88ecd6d8a127c2ce",
    "libpcm4-carplay.so": "3375cb6ad1154f2194d03c4ac6f7b5017d40a004e8aeb93fc8ee2de1850675ec",
}
# Every EU wired v0.4.x build (v0.4.0, v0.4.1, v0.4.2): the rows their
# known-variants registries and manifests add to the US registry.
EU_KNOWN = (
    "/mnt/app/eso/bin/apps/dio_manager|" + ER_STOCK_DIO,
    "/mnt/app/eso/bin/apps/dio_manager|" + ER_WIRED_DIO,
    "/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar|4a2367cf09ba29d393feb906694d058c400ed45dadccb88b375951811f9b6890",
    "/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar|6d973a454fdc3d420645e166df1727a0ea1afabe7205d1543091e156cc05ed1a",
    "/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar|9af3b6aa0c659e61cde6d429ffdf9f9f6c8af921865a4824054bab7785b87729",
    "/mnt/app/root/pcm4-projection/libpcm4-carplay.so|" + EU_FILES["libpcm4-carplay.so"],
    "/mnt/app/root/pcm4-projection/pcm4-projection-runtime|" + EU_FILES["pcm4-projection-runtime"],
)
PAGES = ("pcm4-tests/stage6/full/", "pcm4-tests/stage7/full/")
REGISTRY = "pcm4-tests/stage6/known-variants.manifest"
# Files that name the stock and/or wired dio_manager (or the wired payload) by sha256.
DIO_TEXTS = (
    "pcm4-tests/stage6/full/install.sh", "pcm4-tests/stage7/full/install.sh",
    "pcm4-tests/integration/install.sh", "pcm4-tests/stage6/complete.sh",
    "pcm4-tests/stage6/full/manifest", "pcm4-tests/stage7/full/manifest",
)
MENU = "esd/Launcher-sda0.esd"
PREFIX = "pcm4-wireless/"
HOTSPOT_RULES = (b'wlan_if    = "uap0"\n', b"block in quick on $wlan_if from <blacklist>\n",
                 b"block in quick on $wlan_if inet from !($wlan_if:network) to any\n")

README = """# ER K5126_1 MU1394 Full R2 saved-firewall trial

Use this card on PCM4 `MHI2_ER_POG11_K5126_1` / MU1394 with the exact stock
or supported Alt Screen DIO binary (including the EU wired v0.4.x cards). If an
earlier wireless trial is staged, use its **Reset to Working Wired CarPlay**
action and restart PCM first.

This firmware carries the US MU1476 CarPlay framework relinked at other
addresses: mm-ipod, the iAP2 driver and client and lsd.sh are the US files,
and the HMI classes the add-on patches are identical. The card carries the
US build with this firmware's own SI image, dio_manager, Bluetooth stack,
AirPlay profile, Alt Screen renderer and firewall profiles.

1. Extract the ZIP to SD1. In **PCM4_EU_CarPlay**, run **Verify SD1 writes**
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
   service files and all four factory firewall profiles. **Restore factory EU
   firewall** is available for firewall-only recovery, followed by restart.

The one-boot trial can expire while leaving the saved firewall changes in
place. The added rules allow selected CarPlay traffic from IPv4 devices on the
`uap0` hotspot subnet. The factory blacklist and subnet checks still apply.

After HMI startup, this build starts local CarPlay discovery immediately
if the PCM reports no internet uplink. The runtime log records
`no car uplink at startup; proceeding on 0x8022` when it takes this path.
The car's internet sharing setting is preserved.
"""


def pf_profiles(image50, image70):
    """The factory PF profiles (50 image, cross-checked against 70) and our saved versions."""
    out = {}
    for name, (offset, length, checksum, offset70) in ER_PF.items():
        stock = image50[offset:offset + length]
        if digest(stock) != checksum:
            raise ValueError(f"{name}: unexpected bytes in the 50 image")
        if offset70 is not None:
            if image70[offset70:offset70 + length] != stock:
                raise ValueError(f"{name}: the 70 image differs")
        else:
            # Fragmented in the 70 image: every 256-byte piece must be present.
            for at in range(0, length, 256):
                if image70.find(stock[at:at + 256]) < 0:
                    raise ValueError(f"{name}: piece {at} missing from the 70 image")
        if stock.count(FENCE) != 1 or b"PCM4WirelessCarPlay" in stock:
            raise ValueError(f"{name}: unexpected hotspot fence")
        above = stock.split(FENCE, 1)[0]
        for rule in HOTSPOT_RULES:
            if above.count(rule) != 1:
                raise ValueError(f"{name}: missing hotspot restriction {rule!r}")
        out[f"saved-pf/stock/{name}"] = stock
        out[f"saved-pf/modified/{name}"] = stock.replace(FENCE, ATTACH + FENCE)
    return out


def derive(us_base, eu_wired, er_si, er_dio, er_profile, efs50, efs70, output):
    if digest(us_base.read_bytes()) != US_BASE:
        raise ValueError("Not the pinned US base card.")
    if digest(eu_wired.read_bytes()) != EU_WIRED:
        raise ValueError("Not the pinned EU wired v0.4.2 card.")
    files = checked_card(us_base)
    eu = checked_card(eu_wired)
    us_factory, us_stock_dio, us_wired_dio, _ = PROFILES["us-mu1476"]
    expected = {f"{s}  {n}" for n, s in us_factory.items()} | {
        f"{us_stock_dio}  eso/bin/apps/dio_manager  {us_wired_dio}"}
    if set(files[PREFIX + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("The base card is not the US MU1476 card.")

    stock_dio = er_dio.read_bytes()
    si = er_si.read_bytes()
    profile = er_profile.read_bytes()
    for label, data, want in (("ER stock dio_manager", stock_dio, ER_STOCK_DIO), ("ER SI image", si, ER_SI_IMAGE),
                              ("ER airplay210.profile", profile, ER_AIRPLAY_PROFILE)):
        if digest(data) != want:
            raise ValueError(f"Not the {label}.")
    if not profile.startswith(b"airplay210-profile 1\nsha256=" + ER_FACTORY["eso/lib/libairplay.so"].encode() + b"\n"):
        raise ValueError("airplay210.profile does not name the ER libairplay.")
    if digest(files[PREFIX + "wireless/smartphone_integrator"][0]) != US_SI_IMAGE:
        raise ValueError("The base card's SI image is not the US one.")

    # Wired payloads: ER wired dio_manager, EU v0.4.2 renderer and library.
    wired = wired_dio_patch(stock_dio)
    if digest(wired) != ER_WIRED_DIO:
        raise ValueError("The ER wired dio_manager is not the EU v0.4.x one.")
    for page in PAGES:
        if digest(eu[page + "dio_manager"][0]) != ER_WIRED_DIO:
            raise ValueError(f"EU {page}dio_manager is not e9c9429b.")
        if digest(files[page + "dio_manager"][0]) != us_wired_dio:
            raise ValueError(f"{page}dio_manager: not the US wired dio_manager.")
        files[page + "dio_manager"] = (wired, files[page + "dio_manager"][1])
        for name, want in EU_FILES.items():
            if digest(files[page + name][0]) != US_FILES[name] or digest(eu[page + name][0]) != want:
                raise ValueError(f"{page}{name}: unexpected US or EU build.")
            files[page + name] = (eu[page + name][0], files[page + name][1])

    files[PREFIX + "wireless/smartphone_integrator"] = (si, files[PREFIX + "wireless/smartphone_integrator"][1])
    files[PREFIX + "wireless/dio_manager"] = (stock_dio, files[PREFIX + "wireless/dio_manager"][1])
    files[PREFIX + "airplay210.profile"] = (profile, files[PREFIX + "airplay210.profile"][1])
    saved = pf_profiles(efs50.read_bytes(), efs70.read_bytes())
    for name, data in saved.items():
        if PREFIX + name not in files:
            raise ValueError(f"The base card has no {name}.")
        files[PREFIX + name] = (data, files[PREFIX + name][1])
    sums = files[PREFIX + "saved-pf.sha256"]
    rows = []
    for line in sums[0].decode().splitlines():
        name = line.split("  ", 1)[1]
        rows.append(f"{digest(files[PREFIX + name][0])}  {name}")
    files[PREFIX + "saved-pf.sha256"] = (("\n".join(rows) + "\n").encode(), sums[1])
    update_payload_manifest(files)
    factory = "".join(f"{ER_FACTORY[n]}  {n}\n" for n in us_factory) + \
        f"{ER_STOCK_DIO}  eso/bin/apps/dio_manager  {ER_WIRED_DIO}\n"
    files[PREFIX + "factory.sha256"] = (factory.encode(), files[PREFIX + "factory.sha256"][1])

    swaps = [(us_stock_dio, ER_STOCK_DIO), (us_wired_dio, ER_WIRED_DIO)] + \
        [(US_FILES[n], EU_FILES[n]) for n in EU_FILES]
    for name in DIO_TEXTS:
        data, mode = files[name]
        if us_stock_dio.encode() not in data and us_wired_dio.encode() not in data:
            raise ValueError(f"{name}: names no dio_manager")
        for old, new in swaps:
            data = data.replace(old.encode(), new.encode())
        files[name] = (data, mode)
    for page in PAGES:
        sums = page + "SHA256SUMS"
        rows = files[sums][0].decode().splitlines()
        names = [row.split("  ", 1)[1] for row in rows]
        files[sums] = ("".join(f"{digest(files[page + n][0])}  {n}\n" for n in names).encode(), files[sums][1])
    # The registry keeps the US variants of the shared builds and gains the EU
    # ones. The US dio_manager rows go: the registry feeds the ER identity row
    # for dio_manager, which must accept only ER's own stock and wired builds.
    registry, mode = files[REGISTRY]
    us_dio_rows = {f"/mnt/app/eso/bin/apps/dio_manager|{sha}" for sha in (us_stock_dio, us_wired_dio)}
    lines = registry.decode().splitlines()
    if not us_dio_rows <= set(lines) or any(line.startswith("/mnt/app/eso/bin/apps/dio_manager|")
                                            for line in set(lines) - us_dio_rows):
        raise ValueError("The US registry's dio_manager rows are not the US stock and wired builds.")
    lines = [line for line in lines if line not in us_dio_rows]
    for row in EU_KNOWN:
        if row not in lines:
            lines.append(row)
    files[REGISTRY] = (("\n".join(sorted(set(lines))) + "\n").encode(), mode)
    record_name = "pcm4-tests/stage6/BUILD_RECORD.json"
    record = json.loads(files[record_name][0])
    if record.get("native_hook_sha256") != US_FILES["libpcm4-carplay.so"]:
        raise ValueError("BUILD_RECORD.json does not name the US v0.4.2 wired library.")
    record["native_hook_sha256"] = EU_FILES["libpcm4-carplay.so"]
    for stage in ("stage6", "stage7"):
        record[f"{stage}_full_manifest_sha256"] = digest(files[f"pcm4-tests/{stage}/full/manifest"][0])
    record["known_variant_rows"] = len(set(lines))
    record["region"] = "ER K5126_1 / MU1394 (derive_er_base.py)"
    files[record_name] = ((json.dumps(record, indent=2) + "\n").encode(), files[record_name][1])

    menu, mode = files[MENU]
    menu = replace_once(menu, b"screen PCM4_US_CarPlay main\r\n", b"screen PCM4_EU_CarPlay main\r\n", MENU)
    menu = replace_once(menu, b'    label "Restore factory US firewall"\r\n',
                        b'    label "Restore factory EU firewall"\r\n', MENU)
    files[MENU] = (menu, mode)
    files["README.md"] = (README.encode(), files["README.md"][1])
    install, mode = files["README-INSTALL.md"]
    files["README-INSTALL.md"] = (replace_once(install, b"changes on MU1476;", b"changes on MU1394;",
                                               "README-INSTALL.md"), mode)

    us_names = [us_stock_dio, us_wired_dio, US_SI_IMAGE] + list(US_FILES.values())
    leftovers = [n for n, (d, _) in files.items()
                 if n != REGISTRY and any(v.encode() in d for v in us_names)]
    if leftovers:
        raise ValueError(f"US dio_manager, SI image or wired payload still named in {leftovers}")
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
    print("wired dio_manager", digest(wired))
    for name in sorted(saved):
        print(name, digest(saved[name]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("us_base", "eu_wired", "er_si", "er_dio", "er_profile", "efs50", "efs70", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    if args.output.exists():
        raise SystemExit("Refusing existing output")
    derive(args.us_base, args.eu_wired, args.er_si, args.er_dio, args.er_profile, args.efs50, args.efs70, args.output)
