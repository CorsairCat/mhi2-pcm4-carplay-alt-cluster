#!/usr/bin/env python3
"""Derive the MU0816 and MU1101 region base cards (0.7.5) and the MU0818 one
(0.7.14) from relinked parents.

    derive_relinked_base.py mu0816 PARENT_BASE.zip SI_IMAGE STOCK_DIO OUTPUT.zip
    derive_relinked_base.py mu1101 PARENT_BASE.zip SI_IMAGE STOCK_DIO OUTPUT.zip
    derive_relinked_base.py mu0818 PARENT_BASE.zip SI_IMAGE STOCK_DIO OUTPUT.zip
    derive_relinked_base.py mu1022 PARENT_BASE.zip SI_IMAGE STOCK_DIO OUTPUT.zip
    derive_relinked_base.py mu1302 PARENT_BASE.zip SI_IMAGE STOCK_DIO OUTPUT.zip

MU0816 (seen on train MHI2_JP_POG11_P0816, rel/CLU8_ASIA, 5.49.12 SR3; export
from a JP-market car) is the MU0815 code relinked: libairplay, NvSS, NvMedia,
mm-ipod, the iAP2 driver and client, lsd.sh and the four factory PF profiles
are the MU0815 files, and every HMI class the add-ons patch or link against is
identical. Its btstack, smartphone_integrator, dio_manager, libutil and
lsd.jxe differ (relinks and build strings). Parent: the MU0815 base card.

MU1101 (seen on train MHI2_CN_POG11_P1101, dev/main, 5.51.6 SR1; export from
a CN-market car) is the MU1394 code relinked: libairplay, NvSS, NvMedia, the
PF profiles, mm-ipod and the iAP2 files equal MU1394, and the HMI classes are
identical. Its btstack, smartphone_integrator, dio_manager, libutil and
lsd.jxe differ. Parent: the MU1394 base card.

MU0818 (seen on train MHI2_CN_POG11_P0818, rel/CLU8_ASIA, 5.49.12 SR3) is the
MU0815 code rebuilt: libairplay, the Wi-Fi files, libutil and every HMI class
equal MU0815; mm-ipod, the iAP2 driver and client and the PF profiles equal
MU0816. Its btstack, smartphone_integrator, dio_manager, lsd.jxe and iap2.cfg
(model string) differ, and libnvss_video differs from MU0815 only in its build
strings (date, host, changelist). The wired renderer checks NvSS by hash, so
the MU0818 card also swaps that hash, in the texts and inside both wired
renderers (the 64-character string only; their new digests follow).
Parent: the MU0815 base card.

MU1022 (seen on train MHI2_CN_POG11_P1022, dev/main, 5.51.6 SR1; export from
a CN-market car; 0.7.20) is the MU1101 code relinked: libairplay, NvSS,
NvMedia, the PF profiles, mm-ipod, the iAP2 files and the Wi-Fi files equal
MU1101. Its btstack (build strings and two trace immediates),
smartphone_integrator (one function rebuilt in place; same addresses),
dio_manager (relinked), libutil (two bytes) and lsd.jxe differ. Parent: the
MU1101 base card.

MU1302 (seen on train MHI2_CN_POG11_P1302, 5.51.6 SR1; export from a CN-market
car; 0.8.0) is the MU1101 code relinked: libairplay, NvSS, NvMedia audio,
mm-ipod, the iAP2 files and the Wi-Fi files equal MU1101. Its PF profiles do
not: they are the MU1476/MU1502 set, in that export too (0.8.0 assumed MU1101's;
fix_mu1302_pf.py replaces them, 0.8.4). Its
btstack (build strings and the two trace immediates), smartphone_integrator
(MU1101 + 8; the car's file carries the third-party FEC word, the base card
records the file with it restored, b829f359), dio_manager (relinked),
libutil, lsd.jxe and iap2.cfg differ. Parent: the MU1101 base card.

For each, the parent card gets this firmware's own:
  - SI image (si_wireless_patcher.py MU0816 / MU1101 mode, SIHX ABI 3 cave);
  - stock dio_manager and wired dio_manager (tools/prepare_pcm4_loader.py);
  - every installer, manifest, registry and record line that names the
    parent's factory btstack and SI, stock and wired dio_manager, SI image or
    (MU0816) lsd.jxe, and factory.sha256;
  - the README stub (package_region.py writes the card READMEs).
The airplay profile, saved-firewall profiles and wired payloads stay the
parent's (same libairplay, NvSS and PF bytes). btstack is region-built.
Every input is pinned; no parent value may remain after the swap.
"""
import argparse
import json
import sys
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / "tools"))
from card_zip import checked_card  # noqa: E402
from card_parts import update_payload_manifest  # noqa: E402
from package import digest  # noqa: E402
from prepare_pcm4_loader import patch as wired_dio_patch  # noqa: E402

PREFIX = "pcm4-wireless/"
REGISTRY = "pcm4-tests/stage6/known-variants.manifest"
RECORD = "pcm4-tests/stage6/BUILD_RECORD.json"
PAGES = ("pcm4-tests/stage6/full/", "pcm4-tests/stage7/full/")

PROFILES = {
    "mu0816": {
        "parent": "f6e0b77a53f0f96cb523038fe02a5b9e2703ba9ddf6023098eb9cff8700718ab",  # MU0815 base
        "train": "MHI2_JP_POG11_P0816",
        "mu": "0816",
        "si_image": "6a121a723512a40295a47ede90a5e426aee5289f8bb3539124d47538712bcfba",
        "stock_dio": "10c4396eea535befebb3298802a7d039dd8ca75258db7465660eb6bcee1a49db",
        "wired_dio": "a044eb2eccedbf1a164e786fa0d7ea29b8beb8b2aafb85af90fec0e936ca5e5d",
        # parent value -> this firmware's value
        "swaps": {
            # factory btstack
            "641629de050e605e0c296e89854373f7bde941949a874e67c877f39608b429e7":
                "6ef393f1b1b9b3a7e451b75bef54a179a4ad4180728ae7743672e0d00e5ba234",
            # factory smartphone_integrator
            "33ec5439cd276fc6bc198d87b7a8f69164089be0d468ccab8f399b12fc597e31":
                "15e1fc29d85f32710a2bbc8d257437a3d0de2fbc13f827c5f2f72d4414f4986e",
            # stock dio_manager
            "c5e2503c7c50bf4da950d6033434306c00d7c51fb213b0360909b63ae14d5d66":
                "10c4396eea535befebb3298802a7d039dd8ca75258db7465660eb6bcee1a49db",
            # wired dio_manager
            "6321ba7bf2ab7a69de79502a13e69655fb81aa2966727b45093c4718995ac1e2":
                "a044eb2eccedbf1a164e786fa0d7ea29b8beb8b2aafb85af90fec0e936ca5e5d",
            # wireless SI image
            "826b3c11b640042e7c6d0265d24a4e1bd98fbc9d7bb2f96d324c57e846fc6260":
                "6a121a723512a40295a47ede90a5e426aee5289f8bb3539124d47538712bcfba",
            # /ifs/lsd.jxe (the wired complete.sh checks it)
            "a6f22e6443d5f4611e1157a02c25d54ae7ddb36c7283eb588b4dcd3bb8fc39e5":
                "eb730ac8ebb13d3cc46ae9829949b64a8ea77d9c442fd0bad350ba82a0826ba3",
        },
    },
    "mu0818": {
        "parent": "f6e0b77a53f0f96cb523038fe02a5b9e2703ba9ddf6023098eb9cff8700718ab",  # MU0815 base
        "train": "MHI2_CN_POG11_P0818",
        "mu": "0818",
        "si_image": "f85d60d2457596b546c1e987e08e183a09e0111412890f0ae1ceeb3c6e88730f",
        "stock_dio": "12acacae81881be7e8c55c50c5a32b5e06742e3888fc89ac2bf8318c91750775",
        "wired_dio": "f1b9e1420c0b39683314d0c87ed40d11c22c24a70bef8a814c0e1aaca85ce224",
        # libnvss_video: the wired renderer's own identity check
        "runtime_nvss": ("5aa4c683f85ba82045b197032646748035fa7a36fbc142798a9bbb55f3e96521",
                         "19d69f39d0cddf64342d01f1bc74e87462de6db26599b45a64a2249dd1730502"),
        "swaps": {
            # factory btstack
            "641629de050e605e0c296e89854373f7bde941949a874e67c877f39608b429e7":
                "dcfaff6817b84b41e04d7e07a33d4292b63caa45cf7f84c8671407338aa52a0e",
            # factory smartphone_integrator
            "33ec5439cd276fc6bc198d87b7a8f69164089be0d468ccab8f399b12fc597e31":
                "9d4f4be34dd39bc5f336e3d90f7e404e1ce2fb8104c3c73321bd3b7c1f1151af",
            # stock dio_manager
            "c5e2503c7c50bf4da950d6033434306c00d7c51fb213b0360909b63ae14d5d66":
                "12acacae81881be7e8c55c50c5a32b5e06742e3888fc89ac2bf8318c91750775",
            # wired dio_manager
            "6321ba7bf2ab7a69de79502a13e69655fb81aa2966727b45093c4718995ac1e2":
                "f1b9e1420c0b39683314d0c87ed40d11c22c24a70bef8a814c0e1aaca85ce224",
            # wireless SI image
            "826b3c11b640042e7c6d0265d24a4e1bd98fbc9d7bb2f96d324c57e846fc6260":
                "f85d60d2457596b546c1e987e08e183a09e0111412890f0ae1ceeb3c6e88730f",
            # /ifs/lsd.jxe (the wired complete.sh checks it)
            "a6f22e6443d5f4611e1157a02c25d54ae7ddb36c7283eb588b4dcd3bb8fc39e5":
                "4d1a6461ef897abd2cf03970cb5700e8c391f955449ba40a9bd5de5d2ecc0b10",
            # libnvss_video (complete.sh, BUILD_RECORD.json)
            "5aa4c683f85ba82045b197032646748035fa7a36fbc142798a9bbb55f3e96521":
                "19d69f39d0cddf64342d01f1bc74e87462de6db26599b45a64a2249dd1730502",
        },
    },
    "mu1101": {
        "parent": "8aae39874614f66af1913bc50d73d4306e68dafdaf05668b309e4ae73fc5436e",  # MU1394 base
        "train": "MHI2_CN_POG11_P1101",
        "mu": "1101",
        "si_image": "358764108f7e0822aefd8a52edd0e7de73cbe562f138858ff5de87380cb93b10",
        "stock_dio": "17bde8987c03df05f2151f29c8457ea2bc612e9213070170ea069d5466363cd5",
        "wired_dio": "c0e5d47adc3b0d19360b26f8cd95aa707f89247f7f3410d3a8bd823de2853561",
        "swaps": {
            "cabbefc919b7bec8b6547c0354d50aee19bf70e954d48936e52ebe58025489fa":
                "5fd2c581d2dad788812d2758ff4c99fbadc29e31baf3d9e53f35ea3dff8ae64c",
            "c2dc3966a408729ca06599c1030fd4e6f6468232b5dd0ae7808b048075c1da53":
                "b33dd55be332652ced99cfb8fec742ed79cff4462b6e59698184448477bc903b",
            "16ce48ead8d6d9f20fd725dd185348189759183881090fe575af3fc261d23eef":
                "17bde8987c03df05f2151f29c8457ea2bc612e9213070170ea069d5466363cd5",
            "e9c9429b8020205386254b50fc565cf0ad298e6e04441c3e7caee9d59e40057f":
                "c0e5d47adc3b0d19360b26f8cd95aa707f89247f7f3410d3a8bd823de2853561",
            "b2666b00430462b5ada6af9269576f0ac516301939c9ffbbbfb4592a39baa177":
                "358764108f7e0822aefd8a52edd0e7de73cbe562f138858ff5de87380cb93b10",
        },
    },
    "mu1022": {
        "parent": "87c304b97ae1112394dd121a512799afdac5b8150260ba0d874ba54d8b104be0",  # MU1101 base
        "train": "MHI2_CN_POG11_P1022",
        "mu": "1022",
        # The 0.7.20 SI image (current patcher, MU1101 mode); package_region
        # puts the same file on the card as region_si.
        "si_image": "32eb7d36c122eb2c5d05b6697ead9b2202e6cafe781fbe5ee18b5aba9818fb5d",
        "stock_dio": "5b2814bc5907983d1c1bd63eaad91d374646832bef5c2f205bbd3c4484031189",
        "wired_dio": "e34a3d2140e914eee9bc01c574386b30df68209db2ba27d8b58400f0d06a329f",
        "swaps": {
            # factory btstack
            "5fd2c581d2dad788812d2758ff4c99fbadc29e31baf3d9e53f35ea3dff8ae64c":
                "024eb3281248dbc2b26f314e544d888bdd486c02b1062278896c18b2ff727643",
            # factory smartphone_integrator
            "b33dd55be332652ced99cfb8fec742ed79cff4462b6e59698184448477bc903b":
                "06a118d9e128ae159c4fe4f5613d50b1c888aa06f39c4cd3524710a4e723edda",
            # stock dio_manager
            "17bde8987c03df05f2151f29c8457ea2bc612e9213070170ea069d5466363cd5":
                "5b2814bc5907983d1c1bd63eaad91d374646832bef5c2f205bbd3c4484031189",
            # wired dio_manager
            "c0e5d47adc3b0d19360b26f8cd95aa707f89247f7f3410d3a8bd823de2853561":
                "e34a3d2140e914eee9bc01c574386b30df68209db2ba27d8b58400f0d06a329f",
            # wireless SI image
            "358764108f7e0822aefd8a52edd0e7de73cbe562f138858ff5de87380cb93b10":
                "32eb7d36c122eb2c5d05b6697ead9b2202e6cafe781fbe5ee18b5aba9818fb5d",
        },
    },
    "mu1302": {
        "parent": "87c304b97ae1112394dd121a512799afdac5b8150260ba0d874ba54d8b104be0",  # MU1101 base
        "train": "MHI2_CN_POG11_P1302",
        "mu": "1302",
        # The 0.8.0 SI image (si_wireless_patcher.py MU1302 mode on b829f359);
        # package_region puts the same file on the card as region_si.
        "si_image": "f68cb504b4eabdb5cabafd239bb11d8c42690dfc312e5e6ecc27fbea0fea872c",
        "stock_dio": "b8d5468a4d260e02ee92ec7ac7c4cb2c0a854264399a69073f0039e108813bc9",
        "wired_dio": "59da88b3e97a2e9ca009b77226e0dd6971eb01e91ff513bd89cb65a8cf943d51",
        "swaps": {
            # factory btstack
            "5fd2c581d2dad788812d2758ff4c99fbadc29e31baf3d9e53f35ea3dff8ae64c":
                "d358aeca60f0146e06bb3a30e1f81bcde0a7cf4161245cc5c535ba052ebf9295",
            # factory smartphone_integrator (MU1302: the FEC word restored)
            "b33dd55be332652ced99cfb8fec742ed79cff4462b6e59698184448477bc903b":
                "b829f3595fcfca30f147c43482306c46c5b1a03e2acce30f0fa80b3157939fa7",
            # stock dio_manager
            "17bde8987c03df05f2151f29c8457ea2bc612e9213070170ea069d5466363cd5":
                "b8d5468a4d260e02ee92ec7ac7c4cb2c0a854264399a69073f0039e108813bc9",
            # wired dio_manager
            "c0e5d47adc3b0d19360b26f8cd95aa707f89247f7f3410d3a8bd823de2853561":
                "59da88b3e97a2e9ca009b77226e0dd6971eb01e91ff513bd89cb65a8cf943d51",
            # wireless SI image
            "358764108f7e0822aefd8a52edd0e7de73cbe562f138858ff5de87380cb93b10":
                "f68cb504b4eabdb5cabafd239bb11d8c42690dfc312e5e6ecc27fbea0fea872c",
        },
    },
}
# Text files of the base cards that may name a swapped value; any other file
# naming one is an error (binaries, jars and payloads must not).
TEXTS = (
    PREFIX + "factory.sha256", REGISTRY, RECORD,
    "pcm4-tests/stage6/full/install.sh", "pcm4-tests/stage7/full/install.sh",
    "pcm4-tests/integration/install.sh", "pcm4-tests/stage6/complete.sh",
    "pcm4-tests/stage6/full/manifest", "pcm4-tests/stage7/full/manifest",
)

README = """# MU{mu} region base card (derive_relinked_base.py)

Intermediate card for package_region.py, region {region}: the {parent} base
card with the MU{mu} SI image, dio_manager (stock and wired) and factory
identities ({train}). Not for a unit as it is; install the v0.7.5 cards.
"""


def derive(region, parent, si_path, dio_path, output):
    prof = PROFILES[region]
    if digest(parent.read_bytes()) != prof["parent"]:
        raise ValueError("Not the pinned parent base card.")
    files = checked_card(parent)
    si = si_path.read_bytes()
    stock = dio_path.read_bytes()
    if digest(si) != prof["si_image"] or digest(stock) != prof["stock_dio"]:
        raise ValueError("Not the pinned SI image or stock dio_manager.")
    wired = wired_dio_patch(stock)
    if digest(wired) != prof["wired_dio"]:
        raise ValueError("Wired dio_manager differs from the pinned build.")
    swaps = dict(prof["swaps"])
    # Parent digests of every file, to follow them in BUILD_RECORD.json.
    before = {name: digest(data) for name, (data, _) in files.items()}

    def put(name, data):
        files[name] = (data, files[name][1])

    if swaps.get(digest(files[PREFIX + "wireless/smartphone_integrator"][0])) != prof["si_image"] or \
            swaps.get(digest(files[PREFIX + "wireless/dio_manager"][0])) != prof["stock_dio"]:
        raise ValueError("The parent's SI image or stock dio_manager is not the swapped one.")
    put(PREFIX + "wireless/smartphone_integrator", si)
    put(PREFIX + "wireless/dio_manager", stock)
    for page in PAGES:
        if swaps.get(digest(files[page + "dio_manager"][0])) != prof["wired_dio"]:
            raise ValueError(f"{page}dio_manager: not the parent's wired dio_manager.")
        put(page + "dio_manager", wired)
    if "runtime_nvss" in prof:
        old_hash, new_hash = (h.encode() for h in prof["runtime_nvss"])
        for page in PAGES:
            name = page + "pcm4-projection-runtime"
            old = files[name][0]
            if old.count(old_hash) != 1 or len(old_hash) != len(new_hash):
                raise ValueError(f"{name}: expected the parent NvSS hash once.")
            new = old.replace(old_hash, new_hash)
            if swaps.setdefault(digest(old), digest(new)) != digest(new):
                raise ValueError(f"{name}: two renderers with one digest.")
            put(name, new)

    for name in TEXTS:
        data = files[name][0]
        for old, new in swaps.items():
            data = data.replace(old.encode(), new.encode())
        put(name, data)
    for page in PAGES:
        sums = page + "SHA256SUMS"
        names = [row.split("  ", 1)[1] for row in files[sums][0].decode().splitlines()]
        put(sums, "".join(f"{digest(files[page + n][0])}  {n}\n" for n in names).encode())
    update_payload_manifest(files)
    registry = sorted(set(files[REGISTRY][0].decode().splitlines()))
    put(REGISTRY, ("\n".join(registry) + "\n").encode())

    # BUILD_RECORD.json: values that were a parent file's digest follow that file.
    record = json.loads(files[RECORD][0])
    after = {name: digest(data) for name, (data, _) in files.items()}
    for key, value in list(record.items()):
        if isinstance(value, str):
            moved = [n for n, d in before.items() if d == value and n != RECORD]
            if moved and value not in swaps.values():
                record[key] = after[moved[0]]
    if "train" in record:
        record["train"] = prof["train"]
    if "mu" in record:
        record["mu"] = prof["mu"]
    if "known_variant_rows" in record:
        record["known_variant_rows"] = len(registry)
    record["region"] = f"MU{prof['mu']} ({prof['train']}, derive_relinked_base.py)"
    put(RECORD, (json.dumps(record, indent=2) + "\n").encode())
    put("README.md", README.format(region=region, mu=prof["mu"], train=prof["train"],
                                   parent=prof["parent"][:8]).encode())

    leftovers = [n for n, (d, _) in files.items() if n != "SHA256SUMS" and any(k.encode() in d for k in swaps)]
    if leftovers:
        raise ValueError(f"Parent values still named in {leftovers}")
    missing = [v for v in swaps.values() if not any(v.encode() in d for d, _ in files.values())]
    if missing:
        raise ValueError(f"Swapped values named nowhere: {missing}")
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
    print("wired dio_manager", digest(wired))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("region", choices=sorted(PROFILES))
    for name in ("parent", "si", "dio", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    if args.output.exists():
        raise SystemExit("Refusing existing output")
    derive(args.region, args.parent, args.si, args.dio, args.output)
