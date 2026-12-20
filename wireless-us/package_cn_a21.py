#!/usr/bin/env python3
"""A21: A20 r6 plus car name at runtime, the car data app channel over
wireless CarPlay, the web dashboard, CarPlay settings switches and calibrated
vehicle motion (on by default).

- Car name (r7 format, "<model> <last four of the PCM Bluetooth name>"): the
  keeper in cn-iap2-align.sh keeps the current name in
  /ramdisk/var/run/pcm4-wireless/car-name. Before each identification it
  sends, wireless-daemon re-reads that file (CP_CAR_NAME_FILE) and validates
  it (printable, at most 32 characters, no quotes or backslash), falling back
  to the start-up name. A rename therefore reaches the phone at its next
  identification without a restart. The daemon logs only the name's length and
  source.
- Car data app channel (opt-in, iap2-eap-wireless.enabled): wireless-daemon
  declares External Accessory local.pcm4.vdata on the Wi-Fi link and relays
  each session to pcm4-vdata's Unix socket (CP_EAP_SOCKET). A rejection writes
  iap2-eap-wireless.rejected.
- pcm4-vdata: a third transport (that Unix socket), and a web dashboard on TCP
  28510 (GET /). The JSON API needs the pairing key and HMAC.
- CarPlay settings page (stage7 CAR -> CarPlay): "Vehicle data to iPhone",
  "Car data app channel (wireless)", "Vehicle motion to CarPlay". The HMI writes
  /tmp/pcm4-flags-request, and the root keeper applies it to the flag files.
- Vehicle motion: the HMI integrates DSI acceleration and yaw into 200 ms means,
  self-calibrates units and signs, and writes PVM1 /tmp/pcm4-motion.bin. The
  hook sends $PAGCD/$PAACD at most once a second each, only while the phone
  asked. On by default on the wireless link; iap2-motion.disabled turns it off.
  The calibration is kept in motion-calibration through the keeper.
- Hook: the "Identify has no VehicleSpeedData" warning is now only printed
  when it is true, and a replaced identification is checked too.
- Evidence: settings state, the car name length, motion calibration, the
  keeper lines and the Wi-Fi driver events (wifi-driver.txt, MACs anonymised).

Everything else is carried unchanged from r6.
"""
import argparse
import json
import re
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile

from combine_cn import checked_card, write_card
from package import HERE, digest
from package_cn_a12 import ADDON, RECORD, replace_callback
from package_cn_a14 import HOOK, PREFIX
from package_cn_a15 import DAEMON, arm_elf
from package_cn_a18 import ALIGN, SERVICE_MANAGER, VEHICLE
from package_cn_a19 import VDATA
from package_cn_a20 import BTDSI, BTPROBE, shell_gate
from package_cn_a20r6 import BUSY, FEATURE as R6_FEATURE, check_jar as check_r6_jar
from refresh_qnx_shell import update_payload_manifest

FEATURE = "cn-a21-name-eap-dashboard-motion"
MOTION_HELPER = "local/pcm4/CnVehicleMotion.class"
STAGE7_PREFIX = "local/pcm4/Stage7Page"


def jar_text(jar):
    """All class bytes of the jar, for marker checks."""
    with ZipFile(BytesIO(jar.read_bytes())) as built:
        return {name: built.read(name) for name in built.namelist() if name.endswith(".class")}


def check_jar(jar, stage):
    check_r6_jar(jar)
    classes = jar_text(jar)
    if MOTION_HELPER not in classes:
        raise ValueError(f"{jar}: {MOTION_HELPER} is missing.")
    vehicle = b"".join(data for name, data in classes.items() if name.startswith("local/pcm4/CnVehicle"))
    for marker in (b"/tmp/pcm4-motion.bin", b"PVM1", b"/tmp/pcm4-motion-calibration"):
        if marker not in vehicle:
            raise ValueError(f"{jar}: the vehicle classes lack {marker.decode()!r}.")
    for name, data in classes.items():
        if name.startswith("local/pcm4/") and data[7] != 48:
            raise ValueError(f"{jar}: {name} is not Java 1.4.")
    if stage == "stage7":
        page = b"".join(data for name, data in classes.items() if name.startswith(STAGE7_PREFIX))
        for marker in (b"/tmp/pcm4-flags-request", b"/tmp/pcm4-flags-state", b"Vehicle data",
                       b"Car app", b"Motion data", b"Turn guidance"):  # 0.6.7 short labels
            if marker not in page:
                raise ValueError(f"{jar}: Stage7Page lacks {marker.decode()!r}.")


def helpers_for(files, stage, jar, extra):
    """The rebuilt helper classes: r6's, the motion helper, extra (from the HMI
    handoff), and on stage7 every Stage7Page class of the old and new add-on."""
    names = set(VEHICLE) | {BTPROBE, BTPROBE.replace(".class", "$Event.class"), MOTION_HELPER} | set(extra)
    if stage == "stage7":
        old = files[f"pcm4-tests/{stage}/full/" + ADDON][0]
        with ZipFile(BytesIO(old)) as source, ZipFile(BytesIO(jar.read_bytes())) as built:
            names |= {n for n in source.namelist() + built.namelist() if n.startswith(STAGE7_PREFIX)}
    with ZipFile(BytesIO(jar.read_bytes())) as built:
        present = set(built.namelist())
    return {name for name in names if name in present}


def package(source, output, daemon, hook, vdata, stage6, stage7, extra_classes):
    files = checked_card(source)
    if PREFIX + R6_FEATURE not in files or PREFIX + FEATURE in files:
        raise ValueError("Expected the CN A20 r6 card as the source.")

    binaries = {
        DAEMON: arm_elf(daemon.read_bytes(), "wireless-daemon", (
            b"CP_LOCATION_MOTION", b"CP_CAR_NAME_FILE", b"CP_EAP_SOCKET", b"local.pcm4.vdata",
            b"[iap2] car name: ", b"RFCOMM reset kept live Wi-Fi receiver (no STOP)", b"/tmp/carplay_bt_forget",
            b"[wifi-sta] ",
        )),
        HOOK: arm_elf(hook.read_bytes(), "libcarplay_hook.so", (
            b"SI-bound wireless transport installed", b"HIDSingleTouchScreenFillReport", b"IAP2_VEHICLE_MOTION",
            b"CP_MOTION_FILE", b"/tmp/pcm4-motion.bin", b"Identify offers VehicleSpeedData",
            b"motion requested, but the HMI has not calibrated the sensors yet", b"$PAGCD,",
        ), absent=(b"libcarplay_apac.so", b"/tmp/pcm4-vdata.bin")),
        PREFIX + VDATA: arm_elf(vdata.read_bytes(), VDATA, (
            b"iap2_eap_open", b"local.pcm4.vdata", b"vdata-pair.open", b"Vehicle.Speed", b"/tmp/pcm4-vdata.bin",
            b"wifi-ea", b"/api/auth", b"PCM4 vehicle data", b"connect-src 'self'",
        )),
    }
    for name, data in binaries.items():
        if data == files[name][0]:
            raise ValueError(f"{name}: identical to the r6 card.")
        files[name] = (data, files[name][1])

    scripts = {
        ALIGN: (HERE / "cn-iap2-align.sh", (
            b"ln -sP", b"carplay=yes", b"iap2-a19.rejected", b"protocol=local.pcm4.vdata,match::0", b"same_file()",
            b"car-name2", b"car-name-bt", b"pcm4-flags-request", b"pcm4-flags-state", b"motion-calibration",
            b"keeper started", b'--unix "$ram/vdata.sock"', b"car name for the daemon")),
        "runtime.sh": (HERE / "cn-runtime.sh", (
            b"identity aligned with wired iap2.cfg", b"CP_CAR_NAME_FILE", b"CP_EAP_SOCKET", b"iap2-motion.disabled",
            b"iap2-eap-wireless.rejected", b"CP_LOCATION_MOTION=0", b"identification rejected by phone")),
        "carplay-child.sh": (HERE / "carplay-child.sh", (
            b"IAP2_VEHICLE_STATUS=on", b"IAP2_VEHICLE_MOTION=on", b"iap2-motion.disabled",
            b"vehicle-wireless.disabled")),
        "collect-evidence.sh": (HERE / "collect-evidence.sh", (
            b"magic PVD2", b"carplay_bt_forget", b"[wifi-sta]", b"stale device-gone dropped",
            b'tail -n 1500 "$prefix/tmp/pcm4-hook.log"', b"wifi-driver.txt", b"pcm4-flags-state",
            b"motion calibration", b"daemon car name file", b"pairing key present (not copied)", b"<vin?>")),
    }
    for name, (path, markers) in scripts.items():
        body = path.read_bytes()
        for marker in markers:
            if marker not in body:
                raise ValueError(f"{path.name} lacks {marker.decode()!r}.")
        shell_gate(path.name, body)
        if PREFIX + name not in files:
            raise ValueError(f"The r6 card has no {name}.")
        if body == files[PREFIX + name][0]:
            raise ValueError(f"{name}: identical to the r6 card.")
        files[PREFIX + name] = (body, files[PREFIX + name][1])
    evidence = files[PREFIX + "collect-evidence.sh"][0]
    if (b"pidin ar" in evidence or re.search(rb"(cat|cp|od|tail|head|awk|sed|grep)[^\n|;]*vdata\.key", evidence)
            or re.search(rb"(cat|cp|od|tail|head|sed|grep)[^\n|;]*uaputl\.cfg", evidence)
            or any(re.search(rb"\b(cat|cp|tail|head|sed|grep|awk)\b", line) and b"length(" not in line
                   for line in evidence.splitlines() if re.search(rb"car-name2?\"", line))):
        raise ValueError("collect-evidence.sh would copy identifiers, the pairing key, hotspot credentials or "
                         "the car name.")
    for name, (body, _) in sorted(files.items()):
        if name.startswith(PREFIX) and name.endswith(".sh"):
            try:
                shell_gate(name, body)
            except ValueError as error:
                print("note (unchanged script):", error)

    record = json.loads(files[RECORD][0])
    for stage, jar in (("stage6", stage6), ("stage7", stage7)):
        check_jar(jar, stage)
        helpers = helpers_for(files, stage, jar, extra_classes)
        jar_digest, manifest_digest = replace_callback(files, stage, jar, {SERVICE_MANAGER, BTDSI, BUSY}, helpers)
        record[f"{stage}_jar_sha256"] = jar_digest
        record[f"{stage}_manifest_sha256"] = manifest_digest
    files[RECORD] = ((json.dumps(record, indent=2) + "\n").encode(), files[RECORD][1])

    files[PREFIX + FEATURE] = (b"A21: car name updated at each identification, opt-in car data app channel "
                               b"over wireless CarPlay, web dashboard, CarPlay settings switches, calibrated "
                               b"vehicle motion on by default, Wi-Fi driver evidence\n", 0o100644 << 16)
    update_payload_manifest(files, (FEATURE, "wireless-daemon", "libcarplay_hook.so", VDATA, ALIGN, "runtime.sh",
                                    "carplay-child.sh", "collect-evidence.sh"))
    readme, rmode = files["README.md"]
    files["README.md"] = (readme + b"""

## CN A21

Install Wired CarPlay + Alt Screen once from this card (the HMI add-on
changed), restart, then Install Wireless CarPlay and restart again.

1. Car name: the phone shows "<model> <id>" (for example "Cayenne 1A2B").
   Rename the PCM's Bluetooth name, then disconnect and reconnect wireless
   CarPlay without restarting. The new name should appear.
2. Settings: CAR > CarPlay has three new switches: "Vehicle data to iPhone"
   (on), "Car data app channel (wireless)" (off) and "Vehicle motion to
   CarPlay" (on). A change applies at the next phone connection.
3. Vehicle motion: drive about 10 minutes with some acceleration, braking and
   turns. The HMI then calibrates the sensors; before that nothing is sent.
   Collect Wireless Evidence afterwards: vehicle-data.txt shows the
   calibration and the $PAGCD/$PAACD lines.
4. Dashboard: with the iPhone on the car's Wi-Fi, open
   http://<gateway>:28510/ in Safari. The first pairing works while no app has
   paired yet, or within 10 minutes of opening pairing.
5. Car data app channel: switch it on, reconnect, and check that CarPlay still
   connects. If the phone refuses, the next start leaves it out on its own
   (iap2-eap-wireless.rejected).
""", rmode)
    write_card(files, output)
    for name in (DAEMON, HOOK, PREFIX + VDATA):
        print(name.rsplit("/", 1)[-1], digest(files[name][0]))
    for stage in ("stage6", "stage7"):
        print(stage, record[f"{stage}_jar_sha256"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--daemon", type=Path, required=True)
    parser.add_argument("--hook", type=Path, required=True)
    parser.add_argument("--vdata", type=Path, required=True)
    parser.add_argument("--stage6", type=Path, required=True)
    parser.add_argument("--stage7", type=Path, required=True)
    parser.add_argument("--extra-class", action="append", default=[],
                        help="another rebuilt helper class named in the HMI handoff (repeatable)")
    args = parser.parse_args()
    package(args.source, args.output, args.daemon, args.hook, args.vdata, args.stage6, args.stage7,
            args.extra_class)
