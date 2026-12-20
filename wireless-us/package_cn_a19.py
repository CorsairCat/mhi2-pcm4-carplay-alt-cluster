#!/usr/bin/env python3
"""Build the CN A19 wireless card from A18: vehicle data services (plan steps
1-5 of docs/VEHICLE_DATA_PROTOCOL.md).

A19 keeps everything from A18 and adds or replaces:

- the CN callback add-ons: CnVehicleData also reads the Kombi, General and
  DynamicVehicleInfo high/mid-frequency and semi-static DSI attributes and
  writes /tmp/pcm4-vdata.bin ("PVD2": 51 signals, valid bits, f32 values,
  10 Hz). Once a minute it logs a probe line: update rates, the view-option
  validity the car reports, and a check that compares the reported
  acceleration and yaw rate with the change of speed (sign and unit of the
  car's motion signals). PVD1 stays as in A18;
- pcm4-vdata (new): the vehicle data server. Same protocol on two transports:
  TCP 28510 on the CarPlay Wi-Fi (no External Accessory framework, so the
  phone app needs no MFi entitlement) and an iAP2 External Accessory session
  local.pcm4.vdata on the cable through stock libiap2client. Paired apps
  authenticate with HMAC-SHA256 (key in /mnt/persist/pcm4-wireless/vdata.key);
- pcm4-exlap-probe (new): once per boot, 180 s after start, a read-only look
  at the stock EXLAP server on 127.0.0.1:25010 (URL list, auth realm, a few
  vehicle URLs for 10 s; never identity or position);
- motion to CarPlay (opt-in, iap2-motion.enabled): $PAGCD / $PAACD gyro and
  accelerometer sentences from the car's ESC values. wireless-daemon offers
  VehicleGyroData/VehicleAccelerometerData when CP_LOCATION_MOTION=1;
  libcarplay_hook.so sends them when the phone asks; pcm4-iap2-vehicle sends
  them on the cable. Off by default: axis signs and units are unverified;
- libcarplay_hook.so: motion as above. carplay-child.sh also exports
  IAP2_VEHICLE_STATUS/SPEED (vehicle-wireless.disabled turns them off). A19
  thought the CN card never set them; log_A18 shows VehicleStatus already ran,
  so the export only makes it explicit;
- cn-iap2-align.sh: [eap] protocol=local.pcm4.vdata in the wired overlay,
  PAGCD,PAACD in [location] types when motion is enabled, staged fallback
  (iap2-a19.rejected, then iap2-align.rejected), starts pcm4-vdata and the
  probe; cn-firewall.rules: TCP 28510 on uap0; collect-evidence.sh:
  vehicle-data.txt.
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
from package_cn_a15 import DAEMON, arm_elf
from package_cn_a18 import ALIGN, HELPER, SERVICE_MANAGER, VEHICLE, check_jar as check_a18_jar
from refresh_qnx_shell import update_payload_manifest

VDATA = "pcm4-vdata"
PROBE = "pcm4-exlap-probe"
FEATURE = "cn-vehicle-data"


def check_jar(jar):
    check_a18_jar(jar)
    with ZipFile(BytesIO(jar.read_bytes())) as built:
        data = built.read("local/pcm4/CnVehicleData.class")
        dynamic = built.read("local/pcm4/CnVehicleData$Dynamic.class")
    for marker in (b"/tmp/pcm4-vdata.bin", b"motion check", b"probe updates/min"):
        if marker not in data:
            raise ValueError(f"{jar}: CnVehicleData lacks {marker.decode()!r}.")
    if b"updateDynamicVehicleInfoHighFrequent" not in dynamic:
        raise ValueError(f"{jar}: the high-frequency listener is missing.")


def package(source, output, hook, daemon, helper, vdata, probe, stage6, stage7):
    files = checked_card(source)
    factory, stock_dio, wired_dio, _ = PROFILES["cn-k0816-mu0815"]
    expected = {f"{checksum}  {name}" for name, checksum in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if set(files[PREFIX + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("Expected a CN K0816 / MU0815 SD card.")
    if PREFIX + "cn-iap2-align" not in files or PREFIX + HELPER not in files:
        raise ValueError("Expected the CN A18 iAP2 alignment card as the source.")
    if PREFIX + VDATA in files or PREFIX + FEATURE in files:
        raise ValueError("The source card already carries the A19 vehicle data services.")

    new = {
        HOOK: arm_elf(hook.read_bytes(), "libcarplay_hook.so", (
            b"SI-bound wireless transport installed", b"Eso_TouchScreen stock ranges",
            b"vehicle snapshot file feeding", b"IAP2_VEHICLE_MOTION", b"$PAGCD,", b"$PAACD,",
            b"/tmp/pcm4-vdata.bin",
        ), absent=(b"libcarplay_apac.so",)),
        DAEMON: arm_elf(daemon.read_bytes(), "wireless-daemon", (
            b"graft connect-ready: car-initiated reconnect available",
            b"entering passive uap0 watch", b"CP_LOCATION_MOTION",
        )),
        PREFIX + HELPER: arm_elf(helper.read_bytes(), HELPER, (
            b"libiap2client.so.1", b"iap2_vehicle_update", b"iap2_gps_data_send",
            b"/tmp/pcm4-vehicle.bin", b"IAP2_VEHICLE_MOTION", b"/tmp/pcm4-vdata.bin",
        )),
    }
    for name, data in new.items():
        if data == files[name][0]:
            raise ValueError(f"{name}: identical to the A18 build.")
        files[name] = (data, files[name][1])
    binaries = {
        VDATA: arm_elf(vdata.read_bytes(), VDATA, (
            b"iap2_eap_open", b"iap2_eap_event_arm", b"local.pcm4.vdata", b"vdata.key",
            b"vdata-pair.open", b"Vehicle.Speed", b"/tmp/pcm4-vdata.bin",
        )),
        PROBE: arm_elf(probe.read_bytes(), PROBE, (
            b"returnCapabilities", b"Authenticate phase", b"(never read)", b"ident",
        )),
    }
    for name, data in binaries.items():
        files[PREFIX + name] = (data, 0o100755 << 16)

    scripts = {
        ALIGN: (HERE / "cn-iap2-align.sh", (b"ln -sP", b"carplay=yes", b"iap2-align.rejected",
                                            b"protocol=local.pcm4.vdata,match::0", b"iap2-a19.rejected",
                                            b"PAGCD", b"iap2-motion.enabled", b"pcm4-vdata",
                                            b"pcm4-exlap-probe", b"exlap-probe.disabled")),
        "runtime.sh": (HERE / "cn-runtime.sh", (b"identity aligned with wired iap2.cfg",
                                                b"CP_LOCATION_MOTION=1", b"iap2-motion.rejected",
                                                b"identification rejected by phone")),
        "carplay-child.sh": (HERE / "carplay-child.sh", (b"IAP2_VEHICLE_STATUS=on", b"IAP2_VEHICLE_MOTION=on",
                                                         b"vehicle-wireless.disabled")),
        "cn-firewall.rules": (HERE / "cn-firewall.rules", (b"7100, 28510 }", b'label "PCM4 wireless TCP"')),
    }
    for name, (path, markers) in scripts.items():
        data = path.read_bytes()
        for marker in markers:
            if marker not in data:
                raise ValueError(f"{path.name} lacks {marker.decode()!r}.")
        if PREFIX + name not in files:
            raise ValueError(f"The A18 card has no {name}.")
        files[PREFIX + name] = (data, files[PREFIX + name][1])

    # The saved firewall profile (written to /etc/pcm4-carplay-pf.conf by Install)
    # is the same rule file; keep it and its manifest in step.
    saved = PREFIX + "saved-pf/pcm4-carplay-pf.conf"
    if saved not in files or files[saved][0] == files[PREFIX + "cn-firewall.rules"][0]:
        raise ValueError("Expected the A18 saved PF profile to differ from the A19 rules.")
    files[saved] = (files[PREFIX + "cn-firewall.rules"][0], files[saved][1])
    manifest = PREFIX + "saved-pf.sha256"
    lines = files[manifest][0].decode().splitlines()
    if sum(line.endswith("  saved-pf/pcm4-carplay-pf.conf") for line in lines) != 1:
        raise ValueError("saved-pf.sha256 does not list the saved CarPlay rules once.")
    files[manifest] = ("".join(
        f"{digest(files[PREFIX + line.split('  ', 1)[1]][0])}  {line.split('  ', 1)[1]}\n" for line in lines
    ).encode(), files[manifest][1])

    evidence = (HERE / "collect-evidence.sh").read_bytes()
    for marker in (b"Wired iAP2 overlay:", b"iap2-wired.txt", b"vehicle-data.txt", b"pairing key present (not copied)",
                   b"<vin?>", b"pidin -F '%N'"):
        if marker not in evidence:
            raise ValueError(f"collect-evidence.sh lacks {marker.decode()!r}.")
    if b"pidin ar" in evidence or re.search(rb"(cat|cp|od|tail|head|awk|sed|grep)[^\n|;]*vdata\.key", evidence):
        raise ValueError("collect-evidence.sh would copy identifiers or the pairing key.")
    files[PREFIX + "collect-evidence.sh"] = (evidence, files[PREFIX + "collect-evidence.sh"][1])

    record = json.loads(files[RECORD][0])
    for stage, jar in (("stage6", stage6), ("stage7", stage7)):
        check_jar(jar)
        jar_digest, manifest_digest = replace_callback(files, stage, jar, {SERVICE_MANAGER}, VEHICLE)
        record[f"{stage}_jar_sha256"] = jar_digest
        record[f"{stage}_manifest_sha256"] = manifest_digest
    files[RECORD] = ((json.dumps(record, indent=2) + "\n").encode(), files[RECORD][1])

    files[PREFIX + FEATURE] = (b"Vehicle data services: PVD2 snapshot, pcm4-vdata (TCP 28510 on the CarPlay "
                               b"Wi-Fi and EAP local.pcm4.vdata on the cable), EXLAP probe, opt-in "
                               b"PAGCD/PAACD motion for CarPlay.\n", 0o100644 << 16)
    update_payload_manifest(files, (FEATURE, HELPER, ALIGN, VDATA, PROBE, "wireless-daemon",
                                    "libcarplay_hook.so", "runtime.sh", "carplay-child.sh", "cn-firewall.rules"))

    readme, mode = files["README.md"]
    readme += b"""

## CN A19 vehicle data services trial

A19 makes the car's data available to a phone app of your own and prepares
gyro/accelerometer data for CarPlay. Nothing changes in how CarPlay looks.

Install Wired CarPlay + Alt Screen once from this card (the HMI add-on
changed), restart, check wired CarPlay, then Install Wireless CarPlay and
restart again.

1. Wireless: start CarPlay and drive for 5 minutes with a few firm stops and
   turns (that lets the HMI's motion check work out the car's signal signs).
   Collect Wireless Evidence: vehicle-data.txt has the data server log, the
   EXLAP probe and the HMI probe lines.
2. Wired: plug the iPhone in after about 3 minutes; check wired CarPlay
   starts as before. If the iPhone refuses the new identification, A19
   falls back by itself: next restart A18's wired setup
   (iap2-a19.rejected), then stock (iap2-align.rejected).
3. Motion to CarPlay is off. After the evidence confirms the signs, create
   /mnt/persist/pcm4-wireless/iap2-motion.enabled (optional lines signs=+++,
   yaw=deg|rad, acc=ms2|g) and restart.
"""
    files["README.md"] = (readme, mode)
    write_card(files, output)
    for name in (HOOK, DAEMON, PREFIX + HELPER):
        print(name.removeprefix(PREFIX), digest(files[name][0]))
    for name in (VDATA, PROBE):
        print(name, digest(files[PREFIX + name][0]))
    print("stage6/stage7 add-on", record["stage6_jar_sha256"], record["stage7_jar_sha256"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    for option in ("hook", "daemon", "helper", "vdata", "probe", "stage6", "stage7"):
        parser.add_argument(f"--{option}", type=Path, required=True)
    args = parser.parse_args()
    package(args.source, args.output, args.hook, args.daemon, args.helper, args.vdata, args.probe,
            args.stage6, args.stage7)
