#!/usr/bin/env python3
"""Package build-host Wireless CarPlay artifacts for the GEM SD1 launcher."""
import argparse
import hashlib
from pathlib import Path
import stat
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from gem_gate import gate_wireless_release


HERE = Path(__file__).resolve().parent
ACTIONS = {
    "test": "Test Wireless CarPlay",
    "install": "Install Wireless CarPlay",
    "reset": "Reset to Working Wired CarPlay",
}
PAYLOAD = (
    "airplay210.profile", "dio_owner_exec", "libcarplay_hook.so", "mdns_probe",
    "si_startup", "wireless_autoconf", "wireless-daemon", "wireless_runtime",
    "wireless_si_runtime.sh", "wireless/btstack", "wireless/dio_manager",
    "wireless/libsi_adapter.so", "wireless/smartphone_integrator",
)
FACTORY = {
    "eso/bin/apps/btstack": "e33dbac47e47796e55a61947c3b0f0aac21163a7b42f18f97714dcfeea71e87f",
    "eso/bin/apps/smartphone_integrator": "0d3377ccef509d96f206be1d22c4193f71b1a41af6b1cc0143cca8d67f625915",
    "eso/lib/libairplay.so": "bd0fff7f7345d58493611d637bd6bce6362ca01d3b44c5be1e320c4f5c9c3c9c",
}
STOCK_DIO = "0d81a2180cc684a2ae4e448523815f094e3550f65f3780827f7b84be65e31706"
WIRED_DIO = "1186dc88124a727e9a779a98be74a311b965428e7e0e193b270d76d0b3c0034b"
CN_FACTORY = {
    "eso/bin/apps/btstack": "641629de050e605e0c296e89854373f7bde941949a874e67c877f39608b429e7",
    "eso/bin/apps/smartphone_integrator": "33ec5439cd276fc6bc198d87b7a8f69164089be0d468ccab8f399b12fc597e31",
    "eso/lib/libairplay.so": "193a4fd9101ec2aa05e7159cfa307b96500810d379ca74a194f172adc13a46b5",
}
CN_STOCK_DIO = "c5e2503c7c50bf4da950d6033434306c00d7c51fb213b0360909b63ae14d5d66"
CN_WIRED_DIO = "6321ba7bf2ab7a69de79502a13e69655fb81aa2966727b45093c4718995ac1e2"
PROFILES = {
    "us-mu1476": (FACTORY, STOCK_DIO, WIRED_DIO, "US_MU1476_WIRELESS_DEPLOYMENT.md"),
    "cn-k0816-mu0815": (CN_FACTORY, CN_STOCK_DIO, CN_WIRED_DIO, "CN_K0816_MU0815_WIRELESS_DEPLOYMENT.md"),
}
SD = "/net/mmx/fs/sda0"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def package(build, wired, output, profile="us-mu1476"):
    factory, stock_dio, wired_dio, readme = PROFILES[profile]
    payload = {name: (build / name).read_bytes() for name in PAYLOAD}
    for name in ("boot.sh", "carplay-child.sh", "qnx-tools.sh"):
        payload[name] = (HERE / name).read_bytes()
    # The first US candidate's own runtime and filter (history/legacy-us/).
    for name in ("filter.awk", "runtime.sh"):
        payload[name] = (HERE / "history/legacy-us" / name).read_bytes()
    for name in ("btstack", "smartphone_integrator"):
        payload[f"dispatch/{name}"] = (
            "#!/bin/sh\n"
            f'exec /bin/sh /mnt/app/root/pcm4-wireless/boot.sh {name} "$@"\n'
        ).encode()

    if digest(payload["wireless/dio_manager"]) != stock_dio:
        raise ValueError(f"The build input does not match stock DIO for {profile}.")
    airplay_identity = f'sha256={factory["eso/lib/libairplay.so"]}'.encode()
    if airplay_identity not in payload["airplay210.profile"].splitlines():
        raise ValueError(f"The AirPlay profile does not match stock firmware for {profile}.")
    with ZipFile(wired) as card:
        dio = next(name for name in card.namelist() if name.endswith("/stage7/full/dio_manager"))
        verifier = next(name for name in card.namelist() if name.endswith("/stage7/full/pcm4-verify"))
        if digest(card.read(dio)) != wired_dio:
            raise ValueError("The reference card has a different wired DIO image.")
        files = {"pcm4-wireless/pcm4-verify": card.read(verifier)}
    payload["pcm4-verify"] = files["pcm4-wireless/pcm4-verify"]

    files.update({f"pcm4-wireless/{name}": data for name, data in payload.items()})
    files["pcm4-wireless/payload.sha256"] = "".join(
        f"{digest(data)}  {name}\n" for name, data in sorted(payload.items())
    ).encode()
    files["pcm4-wireless/factory.sha256"] = "".join(
        f"{value}  {name}\n" for name, value in factory.items()
    ).encode() + f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}\n".encode()
    files["pcm4-wireless/manage.sh"] = (HERE / "manage.sh").read_bytes()
    files["README.md"] = (HERE.parent / "docs" / readme).read_bytes()
    menu = "screen PCM4_Wireless_CarPlay main\n\n"
    for action, title in ACTIONS.items():
        script = f"esd/scripts/pcm4-wireless-{action}.sh"
        menu += f'script\n    value sys 1 0x0100 "{SD}/{script}"\n    label "{title}"\n\n'
        files[script] = f'''#!/bin/sh
set -eu
export PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin
export LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
unset LD_PRELOAD 2>/dev/null || :
unset PCM4_WIRELESS_ROOT_PREFIX 2>/dev/null || :
[ "$(uname -s)" = QNX ] || exit 2
if [ "${{1:-}}" != --mmx ] && [ -f /usr/apps/MIBRoot ]; then
    exec on -f mmx /bin/sh "{SD}/{script}" --mmx
fi
[ ! -f /usr/apps/MIBRoot ] || exit 2
exec /bin/sh "{SD}/pcm4-wireless/manage.sh" {action}
'''.encode()
    files["esd/Launcher-sda0.esd"] = menu.replace("\n", "\r\n").encode()
    gate_wireless_release(files, SD)
    files["SHA256SUMS"] = "".join(
        f"{digest(data)}  {name}\n" for name, data in sorted(files.items())
    ).encode()
    with ZipFile(output, "x", compression=ZIP_DEFLATED) as bundle:
        for name, data in sorted(files.items()):
            info = ZipInfo(name)
            info.create_system = 3
            mode = 0o644 if name.endswith((".awk", ".esd", ".md", ".profile", ".sha256", "SHA256SUMS")) else 0o755
            info.external_attr = (stat.S_IFREG | mode) << 16
            bundle.writestr(info, data, compress_type=ZIP_DEFLATED)
    with ZipFile(output) as bundle:
        if bundle.testzip() is not None or any(bundle.read(name) != data for name, data in files.items()):
            raise ValueError("Packaged SD files differ from the build inputs.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("wired", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--profile", choices=PROFILES, default="us-mu1476")
    args = parser.parse_args()
    package(args.build, args.wired, args.output, args.profile)
