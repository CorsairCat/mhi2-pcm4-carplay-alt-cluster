#!/usr/bin/env python3
"""Build the CN A12 HMI-evidence card from the A10 HMI-settle card.

A12 keeps the A10 daemon, SI adapter (3.5 s HMI settle) and receiver. log_A11
showed the settle working but no HMI probe output at all, although the add-on
was installed. A12 replaces:
- the CN callback add-ons: the hooked terminalmode classes are emitted as
  Java 1.4 (major 48) like every class of the working Alt Screen add-on (A10
  kept the JXE's major 49); CnSmiProbe logs its class load unconditionally,
  with whether the HMI can see the trial flag; CnWirelessFix ports the Audi
  MHI2Q transition fixes for WLAN CarPlay devices only: replay a CONNECTED
  the HMI dropped during discovery, resume a live SI session on activate, no
  new-device popup, and no automatic deactivateDevice (DSI disconnect to SI);
- manage.sh: keeps /mnt/app/root/pcm4-wireless searchable (umask 077 made it
  0700, hiding cn-hmi-callback from a non-root HMI);
- collect-evidence.sh: records the flag's directory mode, the HMI user and
  whether the Alt Screen add-on's own /tmp files exist.
"""
import argparse
from io import BytesIO
import json
from pathlib import Path
from zipfile import ZipFile

from combine_cn import checked_card, write_card
from package import HERE, PROFILES, digest
from refresh_qnx_shell import update_payload_manifest

PREFIX = "pcm4-wireless/"
ADDON = "pcm4-cluster-addon.jar"
REGISTRY = "pcm4-tests/stage6/known-variants.manifest"
RECORD = "pcm4-tests/stage6/BUILD_RECORD.json"
TM = "de/audi/app/terminalmode/"
STATE = TM + "device/TMDeviceControl$SM$BaseState$"
PROBE = "local/pcm4/CnSmiProbe.class"
FIX = "local/pcm4/CnWirelessFix.class"
HOOKED = {
    TM + "dsi/smartphoneintegration/SmartphoneIntegrationDSILifecycleController$SmartphoneIntegrationDSIListener.class",
    TM + "device/TMDeviceControl.class",
    STATE + "NotDiscoveredState.class",
    STATE + "DiscoveredState.class",
    STATE + "DiscoveredState$ReadyForConnect.class",
    STATE + "DiscoveredState$Busy$SubsystemActive$ActivatingSubsystem.class",
    TM + "smartphone/carplay/CarPlayDSIManager.class",
    TM + "hmi/NewDeviceHMIHandler.class",
    TM + "AutomaticDeviceActivator$EventListener.class",
    TM + "AutomaticDeviceActivator$LastModeTracker.class",
    TM + "smartphone/AbstractDSISmartphoneManager.class",
    TM + "SmartphoneManager.class",
}


def replace_callback(files, stage, jar, extra_hooked=frozenset(), extra_helpers=frozenset()):
    """Swap in a rebuilt callback add-on. Later cards may hook more stock
    classes (extra_hooked) or rebuild helpers already in the add-on
    (extra_helpers); nothing else may change."""
    path = f"pcm4-tests/{stage}/full/"
    old, mode = files[path + ADDON]
    new = jar.read_bytes()
    hooked = HOOKED | set(extra_hooked)
    with ZipFile(BytesIO(old)) as source, ZipFile(BytesIO(new)) as built:
        names = source.namelist()
        ours = hooked | {PROBE, FIX} | set(extra_helpers)
        if set(built.namelist()) != set(names) | ours or not ours <= set(built.namelist()):
            raise ValueError(f"The {stage} add-on entries differ from the A10 add-on plus the fix.")
        changed = {name for name in built.namelist()
                   if name not in names or source.read(name) != built.read(name)}
        if not changed or not changed <= ours:
            raise ValueError(f"The {stage} add-on changes more than the SMI hooks: {sorted(changed - ours)}")
        for name in hooked:
            data = built.read(name)
            if data[7] != 48 or not any(helper in data for helper in (
                    b"local/pcm4/CnSmiProbe", b"local/pcm4/CnWirelessFix", b"local/pcm4/CnBluetoothProbe",
                    b"local/pcm4/CnVehicleData", b"local/pcm4/ClusterZoom", b"local/pcm4/CnBootAudio",
                    b"local/pcm4/CnPairWindow")):
                raise ValueError(f"The {stage} hooked class {name} is not a Java 1.4 hooked class.")
        if b"smi probe class loaded enabled=" not in built.read(PROBE):
            raise ValueError(f"The {stage} SMI probe lacks the unconditional class-load line.")
    old_digest, new_digest = digest(old), digest(new)
    files[path + ADDON] = (new, mode)
    for name in ("manifest", "SHA256SUMS"):
        data, entry_mode = files[path + name]
        if data.count(old_digest.encode()) != 1:
            raise ValueError(f"The A10 {stage} add-on hash is missing from {name}.")
        files[path + name] = (data.replace(old_digest.encode(), new_digest.encode()), entry_mode)
    data, entry_mode = files[REGISTRY]
    line = f"/mnt/app/eso/hmi/lsd/jars/{ADDON}|{new_digest}\n".encode()
    if line not in data:
        # Keep earlier hashes so an installed A8-A10 add-on stays a known upgrade.
        files[REGISTRY] = (data + line, entry_mode)
    return new_digest, digest(files[path + "manifest"][0])


def package(source, output, stage6, stage7):
    files = checked_card(source)
    factory, stock_dio, wired_dio, _ = PROFILES["cn-k0816-mu0815"]
    expected = {f"{checksum}  {name}" for name, checksum in factory.items()}
    expected.add(f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}")
    if set(files[PREFIX + "factory.sha256"][0].decode().splitlines()) != expected:
        raise ValueError("Expected a CN K0816 / MU0815 SD card.")
    for feature in ("cn-media-receipt", "cn-hmi-callback", "cn-drain-bound", "cn-hmi-settle"):
        if PREFIX + feature not in files:
            raise ValueError("Expected the CN A10 HMI-settle card as the source.")
    if b"[si-settle] device=" not in files[PREFIX + "wireless/libsi_adapter.so"][0]:
        raise ValueError("The source card does not carry the A10 SI adapter.")

    manage = (HERE / "manage.sh").read_bytes()
    if b'chmod 755 "$root"' not in manage:
        raise ValueError("manage.sh lacks the payload directory mode fix.")
    files[PREFIX + "manage.sh"] = (manage, files[PREFIX + "manage.sh"][1])
    evidence = (HERE / "collect-evidence.sh").read_bytes()
    if b"pidin user" not in evidence:
        raise ValueError("collect-evidence.sh lacks the HMI user evidence.")
    files[PREFIX + "collect-evidence.sh"] = (evidence, files[PREFIX + "collect-evidence.sh"][1])
    feature = "cn-hmi-evidence"
    files[PREFIX + feature] = (b"Java 1.4 SMI hooks, WLAN CarPlay HMI transition fixes and a searchable payload directory.\n",
                               0o100644 << 16)
    update_payload_manifest(files, (feature,))

    record = json.loads(files[RECORD][0])
    for stage, jar in (("stage6", stage6), ("stage7", stage7)):
        jar_digest, manifest_digest = replace_callback(files, stage, jar)
        record[f"{stage}_jar_sha256"] = jar_digest
        record[f"{stage}_manifest_sha256"] = manifest_digest
    files[RECORD] = ((json.dumps(record, indent=2) + "\n").encode(), files[RECORD][1])

    readme, mode = files["README.md"]
    readme += b"""

## CN A12 HMI-evidence trial

A12 keeps the A10 start order fix, makes the HMI evidence work and adds HMI
transition fixes for the wireless phone: no "new device" popup, no automatic
HMI disconnect, and a replay of a connection the HMI missed during discovery. Install
Wired CarPlay + Alt Screen once from this card, restart, check that wired
CarPlay still works, then run Test Wireless CarPlay and restart again. If the
phone stays on loading, wait at least 30 seconds, use Collect Wireless
Evidence, wait another 30 seconds and collect again, all before any reset.
"""
    files["README.md"] = (readme, mode)
    write_card(files, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--stage6-callback", type=Path, required=True)
    parser.add_argument("--stage7-callback", type=Path, required=True)
    args = parser.parse_args()
    package(args.source, args.output, args.stage6_callback, args.stage7_callback)
