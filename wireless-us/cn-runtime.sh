#!/bin/sh
# Keep the hotspot exceptions tied to the lifetime of this daemon.
set -eu
umask 077
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
root=$prefix/mnt/app/root/pcm4-wireless
ram=$prefix/ramdisk/var/run/pcm4-wireless
state=$prefix/mnt/persist/pcm4-wireless
export H="$root"
export CP_ENV_FILE="$state/unit.env"
export CARPLAY_SI_POLICY_PATH="$state/wireless_policy.conf"
export CP_WIRELESS_LOG=-
if [ -f "$root/cn-pairing-retry" ]; then
    export CP_SETTINGS_DISABLED=1
fi
export LD_LIBRARY_PATH=/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
export IPL_CONFIG_DIR="${IPL_CONFIG_DIR:-/etc/eso/production}"
export IPL_CONFIG_DIR_DIO_MANAGER="${IPL_CONFIG_DIR_DIO_MANAGER:-$IPL_CONFIG_DIR}"
export CP_SI_CONTROL="${CP_SI_CONTROL:-/tmp/carplay_si_control.sock}"
unset LD_PRELOAD 2>/dev/null || :
# Region (pcm4-wireless/region.conf, written by package_region.py): the log
# label and the fallback accessory firmwareVersion. Without the file: CN A21.
label=CN
train=MHI2_CN_POG11_K0816
if [ -r "$root/region.conf" ]; then
    v=$(sed -n 's/^label=\([A-Z][A-Z]*\)$/\1/p' "$root/region.conf" | sed -n 1p)
    [ -z "$v" ] || label=$v
    v=$(sed -n 's/^train=\([A-Za-z0-9_]*\)$/\1/p' "$root/region.conf" | sed -n 1p)
    [ -z "$v" ] || train=$v
fi

running() { [ -f "$ram/active" ] && [ ! -f "$state/resetting" ]; }
running || exit 0
child=
identity_dir=
clear=0
finish() {
    status=$?
    trap - 0
    if [ "$clear" = 1 ] && ! sh "$root/cn-firewall.sh" close; then
        echo 'Could not clear the CarPlay PF anchor. Restart PCM.'
        status=78
    fi
    if [ -n "$child" ]; then
        kill -TERM "$child" 2>/dev/null || true
        wait "$child" 2>/dev/null || true
    fi
    rm -f "$ram/session.verified" "$ram/session.media" "$ram"/session.*.new
    if [ -n "$identity_dir" ]; then
        rm -rf "$identity_dir" || status=78
    fi
    rm -f "$ram/runtime.pid"
    exit "$status"
}
trap finish 0
trap 'exit 1' 1 2 15
echo "$$" > "$ram/runtime.pid"
rm -f "$ram/session.verified" "$ram/session.media" "$ram"/session.*.new
if [ -f "$root/cn-media-receipt" ]; then
    export CP_CN_RECEIPT_PATH="$ram/session.media"
    export CP_CN_RUNTIME_PID=$$
fi

while running; do
    result=0
    "$root/wireless_autoconf" --output "$CP_ENV_FILE" || result=$?
    case "$result" in
        0) break ;;
        75|76) sleep 3 ;;
        *) exit "$result" ;;
    esac
done
running || exit 0
[ -r "$CP_ENV_FILE" ] || exit 78
. "$CP_ENV_FILE"
# A18: identify to the iPhone with the same accessory identity the wired
# stock driver uses (/etc/mm/iap2.cfg [accessory]), so the phone sees one car.
# The serial stays per-unit; name and CarPlay display name are the car name.
# $state/iap2-identity.legacy restores the A17 identity.
wired_name= wired_manufacturer= wired_firmware=
wired_cfg=$prefix/ramdisk/var/run/pcm4-iap2/iap2.stock.cfg
[ -r "$wired_cfg" ] || wired_cfg=$prefix/etc/mm/iap2.cfg
if [ ! -f "$state/iap2-identity.legacy" ] && [ -r "$wired_cfg" ]; then
    wired_value() {
        awk -v want="$1" '
            { sub(/\r$/, "") }
            /^[ \t]*\[/ { s = $0; gsub(/[ \t\[\]]/, "", s); sec = s; next }
            sec == "accessory" && index($0, want "=") == 1 {
                v = substr($0, length(want) + 2)
                if (v ~ /^[A-Za-z0-9 ._-]+$/) print v
                exit
            }
        ' "$wired_cfg"
    }
    wired_name=$(wired_value name)
    wired_manufacturer=$(wired_value manufacturer)
    wired_firmware=$(wired_value firmware_version)
    wired_model=$(wired_value model)
    wired_hardware=$(wired_value hardware_version)
    if [ -n "$wired_name" ] && [ -n "$wired_manufacturer" ] && [ -n "$wired_firmware" ] &&
        [ -n "$wired_model" ] && [ -n "$wired_hardware" ]; then
        export CP_MODEL="$wired_model" CP_HARDWARE="$wired_hardware"
        export CP_VEHICLE_DISPLAY_NAME="${CP_VEHICLE_DISPLAY_NAME:-Porsche}"
        echo "$label CarPlay accessory identity aligned with wired iap2.cfg."
    else
        wired_name= wired_manufacturer= wired_firmware=
        echo "$label CarPlay wired iap2.cfg identity unusable; keeping the A17 identity."
    fi
    # The car is named after the PCM Bluetooth name on both links (factory
    # name: "<name> - <family>"; see cn-iap2-align.sh). The first boot waits
    # up to 30 s for the HMI to report it; later boots use the kept name at
    # once. The name is not logged.
    car_name=
    if [ -f "$root/cn-iap2-align.sh" ]; then
        car_name=$(sh "$root/cn-iap2-align.sh" name 30 2>/dev/null) || car_name=
    fi
    if [ -n "$car_name" ]; then
        wired_name=$car_name
        export CP_VEHICLE_DISPLAY_NAME="$car_name"
        # A21: the keeper in cn-iap2-align.sh keeps the current name in this
        # file; the daemon re-reads it before every identification (rename
        # without a restart) and falls back to the name above.
        export CP_CAR_NAME_FILE="$ram/car-name"
        echo "$label CarPlay car name set (${#car_name} bytes; PCM Bluetooth name, family suffix on the factory name, or its fallback; updated at each identification)."
    else
        echo "$label CarPlay car name unavailable; using the wired accessory name."
    fi
fi
# A21: VehicleGyroData / VehicleAccelerometerData are offered by default (the
# HMI calibrates the units and signs while driving; nothing is sent before).
# Off with iap2-motion.disabled (CarPlay settings page) or vehicle-wireless.disabled.
# A21: the car data app channel (External Accessory local.pcm4.vdata over the
# wireless CarPlay link, relayed to pcm4-vdata) is opt-in: iap2-eap-wireless.enabled.
# Staged fallback: if the phone rejects the identification, the EAP offer is
# blamed first (iap2-eap-wireless.rejected); a rejection without it blames
# motion (iap2-motion.rejected). Delete the marker to try again.
rm -f "$ram/motion-offered" "$ram/eap-offered" 2>/dev/null || :
eap_offered=0
if [ -f "$state/iap2-eap-wireless.enabled" ] && [ ! -f "$state/iap2-eap-wireless.rejected" ] &&
    [ ! -f "$state/vdata.disabled" ] && [ -x "$root/pcm4-vdata" ]; then
    export CP_EAP_SOCKET="$ram/vdata.sock"
    eap_offered=1
    : > "$ram/eap-offered" 2>/dev/null || :
    echo "$label CarPlay car data app channel (External Accessory local.pcm4.vdata) offered in the identification."
fi
motion_offered=0
if [ ! -f "$state/iap2-motion.disabled" ] && [ ! -f "$state/iap2-motion.rejected" ] &&
    [ ! -f "$state/vehicle-wireless.disabled" ]; then
    export CP_LOCATION_MOTION=1
    motion_offered=1
    : > "$ram/motion-offered" 2>/dev/null || :
    echo "$label CarPlay vehicle motion (gyro, accelerometer) offered in the identification."
else
    export CP_LOCATION_MOTION=0
    echo "$label CarPlay vehicle motion not offered (switched off or rejected before)."
fi
if [ "$eap_offered" = 1 ] || [ "$motion_offered" = 1 ]; then
    (
        while [ -f "$ram/active" ]; do
            if grep -q 'identification rejected by phone' "$ram/runtime.log" 2>/dev/null; then
                if [ "$eap_offered" = 1 ]; then
                    echo 'wireless identification rejected with the EAP offer' > "$state/iap2-eap-wireless.rejected" 2>/dev/null || :
                    echo "$label CarPlay identification rejected with the car data app channel offered; the next start drops it." >> "$ram/runtime.log"
                else
                    echo 'wireless identification rejected with motion offered' > "$state/iap2-motion.rejected" 2>/dev/null || :
                    echo "$label CarPlay identification rejected with motion offered; the next start drops motion." >> "$ram/runtime.log"
                fi
                break
            fi
            sleep 10
        done
    ) </dev/null >/dev/null 2>&1 &
fi
[ -r "$IPL_CONFIG_DIR/framework.json" ] &&
    [ -r "$IPL_CONFIG_DIR_DIO_MANAGER/dio_manager.json" ] || {
    echo "$label CarPlay factory framework or DIO configuration is unreadable." >&2
    exit 78
}
case "$CP_SI_CONTROL" in /*) ;; *) exit 78 ;; esac
if config_check=$("$root/wireless-daemon" --check-config 2>&1); then
    [ -z "$config_check" ] || echo "$config_check"
    echo "$label CarPlay factory accessory identity verified."
else
    echo "$config_check" >&2
    case "$config_check" in
        *'missing/string required: iap2.accessoryIdentification.displayName'*|\
        *'missing/string required: iap2.accessoryIdentification.manufacturer'*|\
        *'missing/string required: iap2.accessoryIdentification.firmwareVersion'*) ;;
        *) exit 78 ;;
    esac
    mkdir "$ram/dio-config.$$" || exit 78
    identity_dir=$ram/dio-config.$$
    cat > "$identity_dir/dio_manager.json" <<IDENTITY || exit 78
{
  "iap2": {
    "accessoryIdentification": {
      "displayName": "${wired_name:-Porsche PCM4}",
      "manufacturer": "${wired_manufacturer:-Porsche}",
      "firmwareVersion": "${wired_firmware:-$train}"
    }
  }
}
IDENTITY
    export IPL_CONFIG_DIR_DIO_MANAGER="$identity_dir"
    "$root/wireless-daemon" --check-config || exit 78
    echo "$label CarPlay fallback accessory identity verified."
fi
running || exit 0
clear=1
sh "$root/cn-firewall.sh" open
running || exit 0
"$root/wireless_runtime" "$root/wireless-daemon" &
child=$!
# Saved PF monitoring runs pfctl twice per check. Keep the 2 s liveness
# poll but verify the live rules every 10 s during a session.
ticks=0
while kill -0 "$child" 2>/dev/null && running; do
    sleep 2
    running || exit 0
    ticks=$((ticks + 1))
    [ "$ticks" -ge 5 ] || continue
    ticks=0
    sh "$root/cn-firewall.sh" check || exit 78
done
running || exit 0
result=0
wait "$child" || result=$?
child=
exit "$result"
