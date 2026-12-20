#!/usr/bin/env python3
"""Build the CN A16 wireless card from A15: crash fix, GPS and touch.

A15 car logs (log-a15-connectionunstable) showed three problems:

- Connection lost after a restart: the wireless PCM4 hook dropped its
  session reference inside the session teardown, before stock teardown ran.
  When that was the last reference the session finalized in the middle of
  the teardown, and stock then freed the AirTunes clock a second time
  (SIGABRT in AirTunesClock_Finalize, SIGSEGV in the clock thread). SI was
  left in native state 18 until the next restart.
- Vehicle GPS never reached the phone: the layout guard looked up
  util::UnicodeString8::utf8() with dlsym(RTLD_DEFAULT), which returns the
  PLT stub dio_manager exports for it, not libutil's code, so the verified
  byte check always failed and forwarding stayed disabled.
- Touch drifted towards the left and right edges: the 2-contact multitouch
  descriptor declared X 0..1023 and Y 0..479, while the stock touch reports
  it promotes keep the stock Eso_TouchScreen scale.

A16 keeps everything from A15 and replaces:
- libpcm4-carplay.so: releases retained session references only after
  stock teardown returns and outside its lock
  (patch: cn-a16-pcm4-teardown.patch);
- libcarplay_hook.so: resolves utf8() through libutil.so's own handle and
  checks that it lies in libutil.so; copies the stock Eso_TouchScreen X/Y
  ranges into the multitouch descriptor and keeps the stock descriptor when
  they cannot be read (patch: cn-a16-gps-touch.patch);
- wireless-daemon: after a power edge, a phone that has not answered yet is
  probed five more times one minute apart before passive watch, instead of
  going passive after about 80 s (patch: cn-a16-boot-probes.patch).
"""
import argparse
from pathlib import Path

from combine_cn import checked_card, write_card
from package import PROFILES, digest
from package_cn_a14 import HOOK, PREFIX
from package_cn_a15 import DAEMON, PCM4, arm_elf
from refresh_qnx_shell import update_payload_manifest


def package(source, output, hook, pcm4, daemon):
    files = checked_card(source)
    factory, stock_dio, wired_dio, _ = PROFILES["cn-k0816-mu0815"]
    expected = {f"{checksum}  {name}" for name, checksum in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if set(files[PREFIX + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("Expected a CN K0816 / MU0815 SD card.")
    if PREFIX + "cn-alt-reconnect" not in files or PCM4 not in files:
        raise ValueError("Expected the CN A15 Alt Screen + reconnect card as the source.")
    if b"Eso_TouchScreen stock ranges" in files[HOOK][0]:
        raise ValueError("The source card already carries the A16 hook.")

    new = {
        HOOK: arm_elf(hook.read_bytes(), "libcarplay_hook.so", (
            b"nvmedia AAC-LC ready", b"cp_pcm4_alt_claim",
            b"PCM4 Alt Screen entry redirect accepted",
            b"Eso_TouchScreen stock ranges", b"keeping stock descriptor",
            b"CFDataGetBytePtr", b"libutil.so",
            b"CN wireless vehicle GPS forwarding %s", b"GPS layout guard: utf8 symbol unavailable",
        )),
        PCM4: arm_elf(pcm4.read_bytes(), "libpcm4-carplay.so", (
            b"wireless-paired-mode", b"setup-paired-claim", b" for paired wireless",
        )),
        DAEMON: arm_elf(daemon.read_bytes(), "wireless-daemon", (
            b"graft connect-ready: car-initiated reconnect available",
            b"entering passive uap0 watch",
        )),
    }
    for name, data in new.items():
        if data == files[name][0]:
            raise ValueError(f"{name}: identical to the A15 build.")
        files[name] = (data, files[name][1])

    feature = "cn-stable-gps-touch"
    files[PREFIX + feature] = (b"PCM4 teardown keeps the session alive until stock teardown returns; "
                               b"vehicle GPS layout check reads libutil; touch keeps stock ranges; "
                               b"slow boot-time Bluetooth probes.\n", 0o100644 << 16)
    update_payload_manifest(files, (feature,))

    readme, mode = files["README.md"]
    readme += b"""

## CN A16 stability, GPS and touch trial

A16 fixes the crash that sometimes lost wireless CarPlay after a restart,
forwards the car's GPS to CarPlay, and maps touch with the PCM's own touch
scale. Install it over A15 with Install Wireless CarPlay and restart. Then:
restart several times and let CarPlay come back by itself (allow up to
6 minutes if the phone is slow to answer); open Maps in CarPlay and check the
position follows the car, also in a tunnel or garage; tap small targets near
the left and right edges. Use Collect Wireless Evidence after each test,
before any reset.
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
