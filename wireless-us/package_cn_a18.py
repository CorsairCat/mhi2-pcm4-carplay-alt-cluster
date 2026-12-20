#!/usr/bin/env python3
"""Build the CN A18 wireless card from A17: car data to the iPhone, wired and
wireless aligned.

A18 keeps everything from A17 and adds or replaces:

- the CN callback add-ons: terminalmode's ServiceManagerImpl starts
  local.pcm4.CnVehicleData, which subscribes to the Kombi (speed, outside
  temperature, range warning), General vehicle states (range) and dynamic
  vehicle states (gear) DSI services and writes one 18-byte snapshot,
  /tmp/pcm4-vehicle.bin ("PVD1" + the 14-byte CarplayBus vehicle payload),
  five times a second. /mnt/app/root/pcm4-wireless/vehicle-data.disabled
  turns it off;
- libcarplay_hook.so: the vehicle module reads that snapshot (the CN HMI has
  no CarplayBus server), so wireless CarPlay gets VehicleStatusUpdate (range,
  outside temperature, range warning) and PASCD speed sentences the iPhone
  already asked for in A15 (patch: cn-a18-vehicle-file.patch);
- pcm4-iap2-vehicle (new): the wired path. It sends the same snapshot through
  the stock libiap2client (iap2_vehicle_update, iap2_gps_data_send) to
  mm-ipod while an iPhone is plugged in;
- cn-iap2-align.sh (new) and boot.sh: once per boot, wired or wireless, a
  process-manager link (not stored) lays a RAM copy of the stock
  /etc/mm/iap2.cfg over it with [vehicle] enabled, PASCD in [location] and,
  when wireless CarPlay is running, [bluetooth] plus [WiFi] carplay=yes with
  the hotspot credentials, so a plugged-in iPhone is offered wireless CarPlay
  for the same car. An identification rejection removes the link and stops
  further attempts (iap2-align.rejected);
- runtime.sh: the wireless daemon identifies with the wired [accessory]
  manufacturer, model, firmware and hardware versions (serial stays per
  unit); iap2-identity.legacy restores the A17 identity;
- car name (both links): like "VW BT 1234", the car is named after the PCM's
  own Bluetooth name. CnVehicleData also subscribes DSIBluetooth
  ATTR_USERFRIENDLYNAME and writes /tmp/pcm4-bt-name; cn-iap2-align.sh caches
  it (car-name) and puts it into the wired [accessory] name and the wireless
  Identify name and vehicle display name. Without it: "Porsche PCM" + the last
  four hex digits of the unit Bluetooth address. car-name.disabled keeps the
  stock name; the name itself is never logged or collected;
- collect-evidence.sh: state.txt reports the overlay, the snapshot and the
  hook's snapshot reader; iap2-wired.txt carries the redacted overlay, the
  helper and HMI logs and matching mm-ipod driver lines.
"""
import argparse
import json
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile

from combine_cn import checked_card, write_card
from package import HERE, PROFILES, digest
from package_cn_a12 import RECORD, TM, replace_callback
from package_cn_a14 import HOOK, PREFIX
from package_cn_a15 import arm_elf
from refresh_qnx_shell import update_payload_manifest

SERVICE_MANAGER = TM + "osgi/ServiceManagerImpl.class"
VEHICLE = {
    "local/pcm4/CnVehicleData.class",
    "local/pcm4/CnVehicleData$Kombi.class",
    "local/pcm4/CnVehicleData$General.class",
    "local/pcm4/CnVehicleData$Dynamic.class",
    "local/pcm4/CnVehicleData$Bluetooth.class",
    "local/pcm4/CnBluetoothAdapter.class",
    "local/pcm4/CnKombiAdapter.class",
    "local/pcm4/CnGeneralAdapter.class",
    "local/pcm4/CnVehicleStatesAdapter.class",
}
HELPER = "pcm4-iap2-vehicle"
ALIGN = "cn-iap2-align.sh"


def check_jar(jar):
    with ZipFile(BytesIO(jar.read_bytes())) as built:
        manager = built.read(SERVICE_MANAGER)
        data = built.read("local/pcm4/CnVehicleData.class")
        for name in VEHICLE:
            if built.read(name)[7] != 48:
                raise ValueError(f"{jar}: {name} is not Java 1.4 bytecode.")
        controller = built.read(TM + "bt/dsi/BTDSIController.class")
        if b"updateUserFriendlyName" not in built.read("local/pcm4/CnVehicleData$Bluetooth.class"):
            raise ValueError(f"{jar}: the Bluetooth name listener is missing.")
    if manager[7] != 48 or b"local/pcm4/CnVehicleData" not in manager:
        raise ValueError(f"{jar}: ServiceManagerImpl does not start CnVehicleData.")
    for marker in (b"/tmp/pcm4-vehicle.bin", b"vehicle-data.disabled", b"pcm4-vehicle",
                   b"/tmp/pcm4-bt-name", b"DSIBluetooth"):
        if marker not in data:
            raise ValueError(f"{jar}: CnVehicleData lacks {marker.decode()!r}.")
    if b"local/pcm4/CnBluetoothProbe" not in controller:
        raise ValueError(f"{jar}: the A17 BTDSIController hook is missing.")


def package(source, output, hook, helper, stage6, stage7):
    files = checked_card(source)
    factory, stock_dio, wired_dio, _ = PROFILES["cn-k0816-mu0815"]
    expected = {f"{checksum}  {name}" for name, checksum in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if set(files[PREFIX + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("Expected a CN K0816 / MU0815 SD card.")
    if PREFIX + "cn-popup-state18" not in files:
        raise ValueError("Expected the CN A17 popup and state-18 card as the source.")
    if PREFIX + HELPER in files or b"vehicle snapshot file" in files[HOOK][0]:
        raise ValueError("The source card already carries the A18 vehicle data.")

    files[HOOK] = (arm_elf(hook.read_bytes(), "libcarplay_hook.so", (
        b"SI-bound wireless transport installed", b"Eso_TouchScreen stock ranges",
        b"vehicle snapshot file feeding", b"/tmp/pcm4-vehicle.bin",
    ), absent=(b"libcarplay_apac.so",)), files[HOOK][1])
    helper_data = arm_elf(helper.read_bytes(), HELPER, (
        b"libiap2client.so.1", b"iap2_vehicle_update", b"iap2_gps_data_send",
        b"/tmp/pcm4-vehicle.bin", b"/dev/ipod0",
    ))
    files[PREFIX + HELPER] = (helper_data, 0o100755 << 16)

    scripts = {
        ALIGN: (HERE / "cn-iap2-align.sh", (b"ln -sP", b"carplay=yes", b"engine=", b"iap2-align.rejected",
                                            b"IdentificationRejected|Exhausted Identify",
                                            b"resolve_name", b"car-name.disabled", b"Porsche PCM")),
        "boot.sh": (HERE / "boot.sh", (b"cn-iap2-align.sh", b"iap2-align-started")),
        "runtime.sh": (HERE / "cn-runtime.sh", (b"identity aligned with wired iap2.cfg", b"iap2-identity.legacy",
                                                             b"cn-iap2-align.sh\" name 30")),
    }
    for name, (path, markers) in scripts.items():
        data = path.read_bytes()
        for marker in markers:
            if marker not in data:
                raise ValueError(f"{path.name} lacks {marker.decode()!r}.")
        files[PREFIX + name] = (data, files.get(PREFIX + name, (None, 0o100755 << 16))[1])

    evidence = (HERE / "collect-evidence.sh").read_bytes()
    for marker in (b"SI state-18 releases", b"Wired iAP2 overlay:", b"HMI vehicle snapshot",
                   b"iap2-wired.txt", b"[Pp]assphrase", b"Car name:"):
        if marker not in evidence:
            raise ValueError(f"collect-evidence.sh lacks {marker.decode()!r}.")
    files[PREFIX + "collect-evidence.sh"] = (evidence, files[PREFIX + "collect-evidence.sh"][1])

    record = json.loads(files[RECORD][0])
    for stage, jar in (("stage6", stage6), ("stage7", stage7)):
        check_jar(jar)
        jar_digest, manifest_digest = replace_callback(files, stage, jar, {SERVICE_MANAGER}, VEHICLE)
        record[f"{stage}_jar_sha256"] = jar_digest
        record[f"{stage}_manifest_sha256"] = manifest_digest
    files[RECORD] = ((json.dumps(record, indent=2) + "\n").encode(), files[RECORD][1])

    feature = "cn-iap2-align"
    files[PREFIX + feature] = (b"Car data (range, outside temperature, range warning, speed) to the iPhone "
                               b"over wired and wireless iAP2; wired config offers wireless CarPlay; "
                               b"wireless identity matches the wired one.\n",
                               0o100644 << 16)
    update_payload_manifest(files, (feature, HELPER, ALIGN))

    readme, mode = files["README.md"]
    readme += b"""

## CN A18 car data and wired/wireless alignment trial

A18 sends car data to the iPhone: range, outside temperature, low-range
warning and vehicle speed (for Maps in tunnels), over wireless and wired
CarPlay. Wired CarPlay also tells the iPhone that this car supports wireless
CarPlay, and both connections now describe the car the same way: the car is
named after the PCM's Bluetooth name (the name the iPhone shows in its
Bluetooth list), like other makers' "BT 1234" names.

Install Wired CarPlay + Alt Screen once from this card (the HMI add-on
changed), restart and check wired CarPlay still works, then Install Wireless
CarPlay and restart again.

1. Wireless: start CarPlay, drive a little, open Maps. Collect Wireless
   Evidence; state.txt should show a non-empty HMI vehicle snapshot and the
   hook's "vehicle snapshot file feeding" line.
2. Wired: wait about 3 minutes after the restart, then plug the iPhone in.
   Check wired CarPlay starts as before, and note the car's name in the
   iPhone's CarPlay settings. The iPhone may offer to use CarPlay
   wirelessly next time. Collect Wireless Evidence; iap2-wired.txt shows what
   the iPhone accepted.
3. If wired CarPlay stops working, unplug, restart the PCM: the stock wired
   configuration comes back on every restart. If the iPhone refused the new
   identification, A18 stops trying by itself (state.txt names
   iap2-align.rejected).
"""
    files["README.md"] = (readme, mode)
    write_card(files, output)
    print("libcarplay_hook.so", digest(files[HOOK][0]))
    print(HELPER, digest(helper_data))
    print("stage6/stage7 add-on", record["stage6_jar_sha256"], record["stage7_jar_sha256"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--hook", type=Path, required=True)
    parser.add_argument("--helper", type=Path, required=True)
    parser.add_argument("--stage6", type=Path, required=True)
    parser.add_argument("--stage7", type=Path, required=True)
    args = parser.parse_args()
    package(args.source, args.output, args.hook, args.helper, args.stage6, args.stage7)
