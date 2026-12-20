#!/usr/bin/env python3
"""Build the CN A17 wireless card from A16: popup back, state 18 released.

A17 keeps everything from A16 (receiver hook, PCM4 library, daemon) and
replaces:

- libsi_adapter.so: PCM4 SI finishes a wireless cleanup (pending job 2) with
  event 19, which returns it to idle (app -1), only once the handler's
  "receiver stopped" byte is set. SI's own child-stopped callback sets it;
  the adapter's reset_jobs() clears it (on the Audi SI the byte is tested the
  other way round). When the receiver had already gone before the cleanup,
  or its stop notification was lost, SI stayed in state 18 with app 0 until
  restart (A9/A10 failed START, A15 boot 000516 crash). The SI tick now does
  what the stock callback does once the wireless receiver has been gone 3 s
  in exactly that state. It also reads the HMI's popup refusal
  (/tmp/pcm4-wireless-refusal) and records it in the phone policy, so the
  car stops re-admitting a phone the driver declined; a manual connect from
  the PCM clears it (patch: cn-a17-si-release-refusal.patch);
- the CN callback add-ons: CnWirelessFix no longer suppresses the stock
  new-device popup for wireless phones (stock shows it only while the
  phone's accept state is INITIAL). A Native, Decline or close answer is
  written for SI, saved when the HMI remembers the answer. A newly paired
  phone now gets the daemon's bounded CarPlay probe: the A9 hook in the
  Bluetooth app's BluetoothDSIListener never ran on the car, so terminalmode's
  BTDSIController (whose hooks do load) is subscribed to the trusted-device
  list and feeds CnBluetoothProbe, which writes /tmp/carplay_bt_probe.
  Before, a phone paired from the PCM menu was never offered CarPlay over
  Bluetooth; only the iPhone's Wi-Fi CarPlay setup worked;
- collect-evidence.sh: state.txt reports the touch mode (multitouch with
  stock ranges, or a single-touch fallback WARNING), SI state-18 releases and
  popup refusals.
"""
import argparse
import json
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile

from combine_cn import checked_card, write_card
from package import HERE, PROFILES, digest
from package_cn_a12 import FIX, RECORD, TM, replace_callback
from package_cn_a14 import PREFIX
from package_cn_a15 import arm_elf
from refresh_qnx_shell import update_payload_manifest

SI_ADAPTER = PREFIX + "wireless/libsi_adapter.so"
BT_CONTROLLER = TM + "bt/dsi/BTDSIController.class"
BT_PROBE = {"local/pcm4/CnBluetoothProbe.class", "local/pcm4/CnBluetoothProbe$Event.class"}


def check_jar(jar):
    with ZipFile(BytesIO(jar.read_bytes())) as built:
        fix = built.read(FIX)
        controller = built.read(BT_CONTROLLER)
        probe = built.read("local/pcm4/CnBluetoothProbe.class")
    if controller[7] != 48 or b"local/pcm4/CnBluetoothProbe" not in controller:
        raise ValueError(f"{jar}: BTDSIController does not feed CnBluetoothProbe.")
    for marker in (b"trusted-device notification requested via terminalmode", b"/tmp/carplay_bt_probe"):
        if marker not in probe:
            raise ValueError(f"{jar}: CnBluetoothProbe lacks {marker.decode()!r}.")
    for marker in (b"/tmp/pcm4-wireless-refusal", b"new-device popup left to stock",
                   b"popup refusal handed to SI", b"activationTimeout"):
        if marker not in fix:
            raise ValueError(f"{jar}: CnWirelessFix lacks {marker.decode()!r}.")
    if b"new-device popup suppressed" in fix:
        raise ValueError(f"{jar}: CnWirelessFix still suppresses the popup.")


def package(source, output, si_adapter, stage6, stage7):
    files = checked_card(source)
    factory, stock_dio, wired_dio, _ = PROFILES["cn-k0816-mu0815"]
    expected = {f"{checksum}  {name}" for name, checksum in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if set(files[PREFIX + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("Expected a CN K0816 / MU0815 SD card.")
    if PREFIX + "cn-stable-gps-touch" not in files:
        raise ValueError("Expected the CN A16 stability, GPS and touch card as the source.")
    if b"state 18 released" in files[SI_ADAPTER][0]:
        raise ValueError("The source card already carries the A17 SI adapter.")

    adapter = arm_elf(si_adapter.read_bytes(), "libsi_adapter.so", (
        b"[si-settle] device=", b"[si-drain] released wireless child",
        b"state 18 released: receiver gone", b"/tmp/pcm4-wireless-refusal",
        b"HMI refusal recorded",
    ))
    files[SI_ADAPTER] = (adapter, files[SI_ADAPTER][1])

    evidence = (HERE / "collect-evidence.sh").read_bytes()
    for marker in (b"pcm4-hook.txt", b"Touch WARNING: single-touch fallback",
                   b"SI state-18 releases", b"Daemon new-peer Bluetooth probes"):
        if marker not in evidence:
            raise ValueError(f"collect-evidence.sh lacks {marker.decode()!r}.")
    files[PREFIX + "collect-evidence.sh"] = (evidence, files[PREFIX + "collect-evidence.sh"][1])

    record = json.loads(files[RECORD][0])
    for stage, jar in (("stage6", stage6), ("stage7", stage7)):
        check_jar(jar)
        jar_digest, manifest_digest = replace_callback(files, stage, jar, {BT_CONTROLLER}, BT_PROBE)
        record[f"{stage}_jar_sha256"] = jar_digest
        record[f"{stage}_manifest_sha256"] = manifest_digest
    files[RECORD] = ((json.dumps(record, indent=2) + "\n").encode(), files[RECORD][1])

    feature = "cn-popup-state18"
    files[PREFIX + feature] = (b"Stock new-device popup for wireless phones with refusals handed to SI; "
                               b"SI finishes a wireless cleanup whose stop notification was lost; "
                               b"a newly paired phone gets the CarPlay Bluetooth probe.\n",
                               0o100644 << 16)
    update_payload_manifest(files, (feature,))

    readme, mode = files["README.md"]
    readme += b"""

## CN A17 CarPlay confirmation and state-18 trial

A17 shows the PCM's own "new device" CarPlay question again for a wireless
phone it has not seen before, and frees the wireless connection by itself if
CarPlay ended without the PCM noticing (it used to need a restart). A phone
paired from the PCM's Bluetooth menu is now offered CarPlay over Bluetooth
right after pairing, without first disconnecting Bluetooth and starting
CarPlay from the iPhone's Wi-Fi settings. Install
Wired CarPlay + Alt Screen once from this card (the HMI add-on changed),
restart and check wired CarPlay still works, then Install Wireless CarPlay and
restart again. Then: forget the phone in the PCM and on the iPhone, and
pair it again from the PCM's Bluetooth menu, with Bluetooth left connected;
the iPhone should ask to use CarPlay within about 10 s. Answer the PCM
question with CarPlay and check CarPlay starts;
repeat and answer with the native choice, then check the car does not keep
starting CarPlay, and that choosing CarPlay for the phone in the PCM device
list brings it back. Also repeat the A16 checks: several restarts, Maps
position and touch near the screen edges. Use Collect Wireless Evidence after
each test, before any reset; state.txt now says whether touch fell back to
single touch.
"""
    files["README.md"] = (readme, mode)
    write_card(files, output)
    print("wireless/libsi_adapter.so", digest(adapter))
    print("stage6/stage7 add-on", record["stage6_jar_sha256"], record["stage7_jar_sha256"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--si-adapter", type=Path, required=True)
    parser.add_argument("--stage6", type=Path, required=True)
    parser.add_argument("--stage7", type=Path, required=True)
    args = parser.parse_args()
    package(args.source, args.output, args.si_adapter, args.stage6, args.stage7)
