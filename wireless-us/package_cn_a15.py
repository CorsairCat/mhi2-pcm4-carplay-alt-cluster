#!/usr/bin/env python3
"""Build the CN A15 wireless Alt Screen + Bluetooth reconnect card from A14.

A14 plays wireless audio, but two things were still missing in the car:

- Alt Screen: the wireless dio_manager (pcm4-wireless/wireless/dio_manager)
  never loaded the PCM4 hook, and wireless stream 111 is sealed with
  ChaCha20-Poly1305 under the paired key, not the wired AES key.
- After an installed restart the car never dialled the phone over Bluetooth:
  SI saved the last phone to its built-in /mnt/persist/carplay policy path
  while the wireless daemon looked for it in /mnt/persist/pcm4-wireless.

A15 keeps everything from A14 and replaces or adds:
- libcarplay_hook.so: exports a narrow stream-111 bridge
  (cp_pcm4_alt_claim/open/release: the paired key never leaves the hook) and
  accepts the PCM4 Alt Screen entry redirects in its libairplay fingerprint
  check only when the jump targets libpcm4-carplay.so
  (patch: cn-a15-alt-bridge.patch);
- libpcm4-carplay.so (new, wireless-only copy): the CN PCM4 hook rebuilt with
  a paired mode that opens stream 111 through that bridge. The wired copy in
  /mnt/app/root/pcm4-projection is not touched
  (patch: cn-a15-pcm4-paired.patch);
- carplay-child.sh: preloads it after libcarplay_hook.so when Alt Screen is
  enabled;
- boot.sh: SI uses the daemon's policy store, migrating an old one once;
- wireless-daemon: logs graft connect-ready, why no phone was dialled, and
  a missing connect-ready (patch: cn-a15-bt-reconnect.patch);
- collect-evidence.sh: redacted policy summary, PCM4 hook trace and video
  health.
"""
import argparse
from pathlib import Path

from combine_cn import checked_card, write_card
from package import HERE, PROFILES, digest
from package_cn_a14 import HOOK, PREFIX
from refresh_qnx_shell import update_payload_manifest

PCM4 = PREFIX + "libpcm4-carplay.so"
DAEMON = PREFIX + "wireless-daemon"
ARM = (b"\x7fELF\x01\x01", b"\x28\x00")


def arm_elf(data, label, markers, absent=()):
    if not data.startswith(ARM[0]) or data[18:20] != ARM[1]:
        raise ValueError(f"{label}: expected a QNX ARM ELF.")
    missing = [m.decode() for m in markers if m not in data]
    if missing or any(m in data for m in absent):
        raise ValueError(f"{label}: unexpected build (missing {missing}).")
    return data


def package(source, output, hook, pcm4, daemon):
    files = checked_card(source)
    factory, stock_dio, wired_dio, _ = PROFILES["cn-k0816-mu0815"]
    expected = {f"{checksum}  {name}" for name, checksum in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if set(files[PREFIX + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("Expected a CN K0816 / MU0815 SD card.")
    if PREFIX + "cn-nvmedia-aac" not in files or PCM4 in files:
        raise ValueError("Expected the CN A14 NvMedia-AAC card as the source.")

    if b"cp_pcm4_alt_claim" in files[HOOK][0]:
        raise ValueError("The source card already carries the Alt Screen bridge.")
    files[HOOK] = (arm_elf(hook.read_bytes(), "libcarplay_hook.so", (
        b"nvmedia AAC-LC ready", b"SI-bound wireless transport installed",
        b"cp_pcm4_alt_claim", b"cp_pcm4_alt_open", b"cp_pcm4_alt_release",
        b"PCM4 Alt Screen entry redirect accepted",
    )), files[HOOK][1])
    files[PCM4] = (arm_elf(pcm4.read_bytes(), "libpcm4-carplay.so", (
        b"wireless-paired-mode", b"wireless-bridge-missing", b"setup-paired-claim",
        b"cp_pcm4_alt_claim", b" for paired wireless",
    )), 0o100755 << 16)
    files[DAEMON] = (arm_elf(daemon.read_bytes(), "wireless-daemon", (
        b"graft connect-ready: car-initiated reconnect available",
        b"no phone to dial", b"never reported connect-ready",
        b"PCM has no Audi Java settings server",
    )), files[DAEMON][1])

    scripts = {name: (HERE / name).read_bytes()
               for name in ("boot.sh", "carplay-child.sh", "collect-evidence.sh")}
    if (b'export CARPLAY_SI_POLICY_PATH="$policy"' not in scripts["boot.sh"]
            or b"$root/libpcm4-carplay.so" not in scripts["carplay-child.sh"]
            or b"pcm4-hook.txt" not in scripts["collect-evidence.sh"]):
        raise ValueError("The wireless-us scripts lack the A15 changes.")
    for name, data in scripts.items():
        files[PREFIX + name] = (data, 0o100755 << 16)

    feature = "cn-alt-reconnect"
    files[PREFIX + feature] = (b"Wireless Alt Screen via the paired stream-111 bridge; "
                               b"SI and daemon share the phone policy for Bluetooth reconnect.\n",
                               0o100644 << 16)
    update_payload_manifest(files, ("libpcm4-carplay.so", feature))

    readme, mode = files["README.md"]
    readme += b"""

## CN A15 Alt Screen and reconnect trial

A15 shows wireless CarPlay on the cluster Alt Screen and lets the car call
the phone over Bluetooth after a restart, instead of waiting for the phone.
The HMI add-on is unchanged from A14. Use Reset Wireless CarPlay with the A14
card still installed (or from this card), restart, then run Test Wireless
CarPlay from this card and restart again. Check the cluster Alt Screen while
CarPlay runs. Then use Install Wireless CarPlay, restart, and leave the phone
alone for up to 3 minutes: CarPlay should come back by itself. Whether or not
it does, use Collect Wireless Evidence after about 3 minutes, before any reset.
"""
    files["README.md"] = (readme, mode)
    write_card(files, output)
    for name in (HOOK, PCM4, DAEMON):
        print(name.removeprefix(PREFIX), digest(files[name][0]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--hook", type=Path, required=True)
    parser.add_argument("--pcm4", type=Path, required=True)
    parser.add_argument("--daemon", type=Path, required=True)
    args = parser.parse_args()
    package(args.source, args.output, args.hook, args.pcm4, args.daemon)
