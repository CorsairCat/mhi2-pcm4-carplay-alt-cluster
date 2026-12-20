#!/usr/bin/env python3
"""Build the CN A20 wireless card from A19: the four issues of the A18 car test.

- Car name stayed "PORSCHE" and the wired overlay never applied:
  cn-iap2-align.sh used cmp and printf, which the unit's shell lacks
  ("skipped: cmp is not available", and `name` printed nothing). The script
  now uses only awk, grep, ln and sed. Separately, the HMI never delivered
  the PCM Bluetooth name to CnVehicleData's own DSIBluetooth listener (the same
  CN behaviour that A17 worked around for trusted devices), and neither
  /tmp/pcm4-vehicle.bin nor /tmp/pcm4-bt-name appeared although the HMI log
  had values: File.renameTo fails on this VM. CnBluetoothProbe now also asks
  terminalmode's BTDSIController for ATTR_USERFRIENDLYNAME (9) and a new hook on
  BTDSIController.updateUserFriendlyName passes the name to CnVehicleData;
  CnVehicleData writes in place when rename fails.
- The CarPlay popup came back after every restart: stock never stores the
  answer for a wireless phone, and A17 always left the popup to stock.
  CnWirelessFix.skipPopup now skips it for a phone SI has connected before
  (known= or last_used= in wireless_policy.conf, not denied, automatic
  connection on). A new phone still gets the confirmation.
- Two fingers did not work: the HMI sends both, but stock dio_manager fills the
  single-contact report from the first only. libcarplay_hook.so interposes
  HIDSingleTouchScreenFillReport, reads the second finger from the event
  array (only for the verified CN K0816 call site and code words), and posts it
  in slot 1 of the 2-contact report. The touch setup lines are now WARN, so
  evidence shows them.
- Wireless CarPlay waits for ignition: not visible in the A18 logs (every boot
  dialled within a second of startupFinishedFlag). collect-evidence.sh writes
  ap-timeline.txt (access point state, runtime milestones; no hotspot name or
  passphrase) to catch it.

collect-evidence.sh also drops cmp, printf and tr, reports two-finger touches,
popup skips, the Bluetooth name path and any /tmp/*.new left by a failed
rename.
"""
import argparse
import json
import re
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile

from combine_cn import checked_card, write_card
from package import HERE, PROFILES, digest
from package_cn_a12 import RECORD, replace_callback
from package_cn_a14 import HOOK, PREFIX
from package_cn_a15 import arm_elf
from package_cn_a18 import ALIGN, SERVICE_MANAGER, VEHICLE
from package_cn_a19 import FEATURE as A19_FEATURE, VDATA, check_jar as check_a19_jar
from refresh_qnx_shell import update_payload_manifest

FEATURE = "cn-a20-touch-name-popup"
BTDSI = "de/audi/app/terminalmode/bt/dsi/BTDSIController.class"
BTPROBE = "local/pcm4/CnBluetoothProbe.class"
UNAVAILABLE = re.compile(rb"\b(?:cmp|date|hexdump|od|printf|rmdir|tr|xxd)\b")


def shell_gate(name, data):
    """The unit's shell has no cmp, date, printf, rmdir or tr (refresh_qnx_shell.py)."""
    for number, line in enumerate(data.splitlines(), 1):
        if line.lstrip().startswith(b"#"):
            continue
        found = UNAVAILABLE.search(line)
        if found:
            raise ValueError(f"{name}:{number} uses {found[0].decode()!r}, which the unit lacks.")


def check_jar(jar):
    check_a19_jar(jar)
    with ZipFile(BytesIO(jar.read_bytes())) as built:
        checks = {
            "local/pcm4/CnVehicleData.class": (b"rename unavailable", b"bluetoothName"),
            BTPROBE: (b"userFriendlyName", b"Bluetooth name notification requested"),
            "local/pcm4/CnWirelessFix.class": (b"/mnt/persist/pcm4-wireless/wireless_policy.conf",
                                              b"new-device popup skipped"),
            BTDSI: (b"userFriendlyName", b"local/pcm4/CnBluetoothProbe"),
        }
        for name, markers in checks.items():
            data = built.read(name)
            for marker in markers:
                if marker not in data:
                    raise ValueError(f"{jar}: {name} lacks {marker.decode()!r}.")


def package(source, output, hook, stage6, stage7):
    files = checked_card(source)
    factory, stock_dio, wired_dio, _ = PROFILES["cn-k0816-mu0815"]
    expected = {f"{checksum}  {name}" for name, checksum in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if set(files[PREFIX + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("Expected a CN K0816 / MU0815 SD card.")
    if PREFIX + A19_FEATURE not in files or PREFIX + VDATA not in files:
        raise ValueError("Expected the CN A19 vehicle data card as the source.")
    if PREFIX + FEATURE in files:
        raise ValueError("The source card already carries the A20 fixes.")

    data = arm_elf(hook.read_bytes(), "libcarplay_hook.so", (
        b"SI-bound wireless transport installed", b"Eso_TouchScreen stock ranges",
        b"vehicle snapshot file feeding", b"IAP2_VEHICLE_MOTION", b"$PAGCD,", b"/tmp/pcm4-vdata.bin",
        b"HIDSingleTouchScreenFillReport", b"two-finger touch started",
        b"two-finger touch: dio_manager touch report layout matches",
    ), absent=(b"libcarplay_apac.so",))
    if data == files[HOOK][0]:
        raise ValueError("libcarplay_hook.so: identical to the A19 build.")
    files[HOOK] = (data, files[HOOK][1])

    scripts = {
        ALIGN: (HERE / "cn-iap2-align.sh", (b"ln -sP", b"carplay=yes", b"iap2-a19.rejected",
                                            b"protocol=local.pcm4.vdata,match::0", b"same_file()",
                                            b"Porsche PCM ", b"pcm4-exlap-probe")),
        "collect-evidence.sh": (HERE / "collect-evidence.sh", (
            b"Wired iAP2 overlay:", b"vehicle-data.txt", b"pairing key present (not copied)", b"<vin?>",
            b"ap-timeline.txt", b"uaputl.cfg present (not copied)", b"Two-finger touches forwarded",
            b"CarPlay popup skipped for a known phone", b"left behind (rename failed)")),
    }
    for name, (path, markers) in scripts.items():
        body = path.read_bytes()
        for marker in markers:
            if marker not in body:
                raise ValueError(f"{path.name} lacks {marker.decode()!r}.")
        shell_gate(path.name, body)
        if PREFIX + name not in files:
            raise ValueError(f"The A19 card has no {name}.")
        if body == files[PREFIX + name][0]:
            raise ValueError(f"{name}: identical to the A19 card.")
        files[PREFIX + name] = (body, files[PREFIX + name][1])
    evidence = files[PREFIX + "collect-evidence.sh"][0]
    if (b"pidin ar" in evidence or re.search(rb"(cat|cp|od|tail|head|awk|sed|grep)[^\n|;]*vdata\.key", evidence)
            or re.search(rb"(cat|cp|od|tail|head|sed|grep)[^\n|;]*uaputl\.cfg", evidence)):
        raise ValueError("collect-evidence.sh would copy identifiers, the pairing key or hotspot credentials.")
    # The scripts A20 leaves alone must already pass; report any that would not.
    for name, (body, _) in sorted(files.items()):
        if name.startswith(PREFIX) and name.endswith(".sh"):
            try:
                shell_gate(name, body)
            except ValueError as error:
                print("note (unchanged script):", error)

    record = json.loads(files[RECORD][0])
    for stage, jar in (("stage6", stage6), ("stage7", stage7)):
        check_jar(jar)
        jar_digest, manifest_digest = replace_callback(files, stage, jar, {SERVICE_MANAGER, BTDSI},
                                                       VEHICLE | {BTPROBE})
        record[f"{stage}_jar_sha256"] = jar_digest
        record[f"{stage}_manifest_sha256"] = manifest_digest
    files[RECORD] = ((json.dumps(record, indent=2) + "\n").encode(), files[RECORD][1])

    files[PREFIX + FEATURE] = (b"A20: car name via terminalmode Bluetooth and in-place HMI files, no CarPlay "
                               b"popup for a known wireless phone, second finger from dio_manager, shell "
                               b"commands the unit has, ignition/AP timeline evidence.\n", 0o100644 << 16)
    update_payload_manifest(files, (FEATURE, ALIGN, "libcarplay_hook.so"))

    readme, mode = files["README.md"]
    readme += b"""

## CN A20 trial: car name, popup, two fingers, ignition evidence

Install Wired CarPlay + Alt Screen once from this card (the HMI add-on
changed), restart, then Install Wireless CarPlay and restart again.

1. Car name: after the restart the iPhone's CarPlay list should show the PCM
   Bluetooth name (Settings > General > CarPlay), not PORSCHE. If the HMI
   gives no name, the fallback is "Porsche PCM" plus the last four digits of
   the unit's Bluetooth address.
2. Popup: connect wireless CarPlay once and accept. After each later restart
   the phone should connect without the PCM popup. A new phone still asks.
3. Two fingers: pinch and two-finger drag in Maps. state.txt shows
   "Two-finger touches forwarded".
4. Ignition: if wireless CarPlay does not start until the engine runs, note
   which state the car was in (PCM on without ignition, ignition on, engine
   running), then Collect Wireless Evidence while it is still waiting;
   ap-timeline.txt shows whether the access point or the HMI is late.
"""
    files["README.md"] = (readme, mode)
    write_card(files, output)
    print("libcarplay_hook.so", digest(files[HOOK][0]))
    print("stage6/stage7 add-on", record["stage6_jar_sha256"], record["stage7_jar_sha256"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    for option in ("hook", "stage6", "stage7"):
        parser.add_argument(f"--{option}", type=Path, required=True)
    args = parser.parse_args()
    package(args.source, args.output, args.hook, args.stage6, args.stage7)
