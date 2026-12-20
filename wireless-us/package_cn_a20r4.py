#!/usr/bin/env python3
"""A20 r4: A20 r3 with vehicle data to the phone switched off on wireless.

log_A20 showed the first wireless session of every boot dropping about 16 s in
(the link stalls, then the phone tears the session down); the second session
stays up. A18 did not drop like this. A18 also had IAP2_VEHICLE_STATUS/SPEED on
(from unit.env), but no HMI vehicle snapshot existed until A19, so no
VehicleStatusUpdate or PASCD ever reached the phone. A20 sends both from about
3 s before the stall. r4 is the A/B test: carplay-child.sh exports both
switches off after unit.env unless /mnt/persist/pcm4-wireless/
vehicle-wireless.enabled exists. Nothing else changes.
"""
import argparse
from pathlib import Path

from combine_cn import checked_card, write_card
from package_cn_a14 import PREFIX
from package_cn_a20 import shell_gate
from package_cn_a20r2 import R3_MARKER
from refresh_qnx_shell import update_payload_manifest

OLD = b"""if [ ! -f "$state/vehicle-wireless.disabled" ]; then
    export IAP2_VEHICLE_STATUS=on IAP2_VEHICLE_SPEED=on
fi
"""
NEW = b"""# A20 r4 A/B test: off unless vehicle-wireless.enabled (unit.env turns
# both on, so they are exported off here, after it).
if [ -f "$state/vehicle-wireless.enabled" ] && [ ! -f "$state/vehicle-wireless.disabled" ]; then
    export IAP2_VEHICLE_STATUS=on IAP2_VEHICLE_SPEED=on
else
    export IAP2_VEHICLE_STATUS=off IAP2_VEHICLE_SPEED=off
fi
"""
FEATURE = "cn-a20r4-no-wireless-vehicle"


def package(source, output):
    files = checked_card(source)
    if R3_MARKER not in files[PREFIX + "promotion-check.sh"][0]:
        raise ValueError("Expected the CN A20 r3 card as the source.")
    name = PREFIX + "carplay-child.sh"
    data, mode = files[name]
    if data.count(OLD) != 1:
        raise ValueError("carplay-child.sh: vehicle switch block not found.")
    data = data.replace(OLD, NEW)
    shell_gate("carplay-child.sh", data)
    files[name] = (data, mode)
    files[PREFIX + FEATURE] = (b"vehicle data to the phone off on wireless (A/B test)\n", 0o100644 << 16)
    update_payload_manifest(files, (FEATURE,))
    readme, rmode = files["README.md"]
    files["README.md"] = (readme + b"""

## CN A20 r4 (A/B test)

Same as r3, but the phone gets no VehicleStatus or PASCD (vehicle speed) over
wireless, as on A18. If the first session after a restart no longer drops,
vehicle data is the trigger. Collect Wireless Evidence either way.
""", rmode)
    write_card(files, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    package(args.source, args.output)
