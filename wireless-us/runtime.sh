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
if [ -f "$root/pcm4ac-pairing-retry" ]; then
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
    v=$(sed -n 's/^label=\([A-Z][A-Z0-9]*\)$/\1/p' "$root/region.conf" | sed -n 1p)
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
    if [ "$clear" = 1 ] && ! sh "$root/pcm4ac-firewall.sh" close; then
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
if [ -f "$root/pcm4ac-media-receipt" ]; then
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
        # 0.6.17: the serial too. Stock iap2.cfg carries a fixed per-firmware
        # value (Media_1.0.61.x), so wired and wireless identify alike; the
        # per-unit MHI2Q-<BT MAC> from unit.env stays only when it is empty.
        wired_serial=$(wired_value serial)
        if [ -n "$wired_serial" ]; then
            export CP_SERIAL="$wired_serial"
            echo "$label CarPlay serial aligned with wired iap2.cfg."
        else
            echo "$label CarPlay wired iap2.cfg has no serial; keeping the per-unit serial."
        fi
    else
        wired_name= wired_manufacturer= wired_firmware=
        echo "$label CarPlay wired iap2.cfg identity unusable; keeping the A17 identity."
    fi
    # The car is named after the PCM Bluetooth name on both links (factory
    # name: "<name> - <family>"; see pcm4ac-iap2-align.sh). The first boot waits
    # up to 30 s for the HMI to report it; later boots use the kept name at
    # once. The name is not logged.
    car_name=
    if [ -f "$root/pcm4ac-iap2-align.sh" ]; then
        car_name=$(sh "$root/pcm4ac-iap2-align.sh" name 30 2>/dev/null) || car_name=
    fi
    if [ -n "$car_name" ]; then
        wired_name=$car_name
        export CP_VEHICLE_DISPLAY_NAME="$car_name"
        # A21: the keeper in pcm4ac-iap2-align.sh keeps the current name in this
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
# 0.8.4-rc1: wireless has its own mDNS responder, pcm4ac-mdnsd (stock mdnsd with
# its socket and pid file in /var/run/mdnsw, answering on uap0 only). The
# stock wired receiver starts and stops the stock mdnsd in /var/run/mdnsd and
# SI's cleanup slays processes named mdnsd; neither touches this one. The
# daemon, the runtime's probe and the wireless receiver (carplay-child.sh)
# reach it through DNSSD_UDS_PATH.
if [ -f "$root/pcm4ac-mdnsd" ]; then
    mdns_dir=$prefix/var/run/mdnsw
    mkdir -p "$mdns_dir" && chmod 755 "$mdns_dir" || exit 78
    export CP_MDNS_BINARY="$root/pcm4ac-mdnsd" CP_MDNS_RUN_DIR="$mdns_dir"
    export DNSSD_UDS_PATH="$mdns_dir/mdnsd"
    echo "$label wireless mDNS responder: pcm4ac-mdnsd (uap0, $DNSSD_UDS_PATH)."
fi
clear=1
sh "$root/pcm4ac-firewall.sh" open
running || exit 0
# Saved PF monitoring runs pfctl twice per check. Keep the 2 s liveness
# poll but verify the live rules every 10 s during a session.
# 0.6.17: the runtime log is in RAM and every writer appends to it (boot.sh
# opened it with >>), so it grew for the whole drive. Past 1 MiB its last
# 3000 lines move to runtime.log.1 and the log is emptied in place; the
# appending writers carry on at the new end. The boot summary lines (read by
# the boot card and Collect logs) are carried over first.
log=$ram/runtime.log
log_max=1048576
rotate_log() {
    [ -f "$log" ] && [ ! -L "$log" ] || return 0
    size=$(wc -c < "$log" | awk '{ print $1 + 0 }') || return 0
    [ "$size" -gt "$log_max" ] || return 0
    rm -f "$log.1.new" "$log.head.new"
    tail -n 3000 "$log" > "$log.1.new" || { rm -f "$log.1.new"; return 0; }
    grep -E '^(Boot: |Identity: |Peer boot decision|Firewall mode|Restore request)' "$log" |
        head -n 20 > "$log.head.new" || :
    mv -f "$log.1.new" "$log.1" || return 0
    : > "$log" || return 0
    cat "$log.head.new" >> "$log" 2>/dev/null || :
    rm -f "$log.head.new"
    echo "Runtime log rotated at ${size} bytes; the previous 3000 lines are in runtime.log.1." >> "$log"
}
# 0.8.3: an unexpected end of the runtime (the daemon died, as after a wired
# release on MU1101 0.8.2) no longer ends wireless for the boot. The runtime
# is started again, with a fresh mDNS responder and daemon, at most
# restart_max times in a row; a runtime that stayed up steady_polls polls
# (about 10 minutes) resets the count. No restart when wireless is being
# stopped (resetting, or active gone), on a clean end (0), when another
# runtime holds the lock (75) or on a configuration error (78).
# 0.8.4: after the quick restarts it keeps trying every slow_delay seconds,
# at most slow_max more times (MU1101 0.8.4-rc2 boot 2: three quick restarts
# 3 s apart met the same stuck mDNS socket and wireless was gone for the boot).
restart_max=${PCM4_RUNTIME_RESTARTS:-3}
restart_delay=${PCM4_RUNTIME_RESTART_DELAY:-3}
slow_max=${PCM4_RUNTIME_SLOW_RESTARTS:-20}
slow_delay=${PCM4_RUNTIME_SLOW_DELAY:-30}
steady_polls=${PCM4_RUNTIME_STEADY_POLLS:-300}
restarts=0
while :; do
    "$root/wireless_runtime" "$root/wireless-daemon" &
    child=$!
    ticks=0
    polls=0
    while kill -0 "$child" 2>/dev/null && running; do
        sleep 2
        running || exit 0
        polls=$((polls + 1))
        [ "$polls" -lt "$steady_polls" ] || restarts=0
        ticks=$((ticks + 1))
        [ "$ticks" -ge 5 ] || continue
        ticks=0
        rotate_log || :
        sh "$root/pcm4ac-firewall.sh" check || exit 78
    done
    running || exit 0
    result=0
    wait "$child" || result=$?
    child=
    case $result in 0|75|78) exit "$result" ;; esac
    if [ "$restarts" -ge $((restart_max + slow_max)) ]; then
        echo "$label wireless runtime ended (status $result); not restarted again this boot ($restart_max + $slow_max restarts)."
        exit "$result"
    fi
    restarts=$((restarts + 1))
    if [ "$restarts" -le "$restart_max" ]; then
        echo "$label wireless runtime ended (status $result); restarting it ($restarts of $restart_max)."
        sleep "$restart_delay"
    else
        echo "$label wireless runtime ended (status $result); restarting it in $slow_delay s (slow retry $((restarts - restart_max)) of $slow_max)."
        waited=0
        while [ "$waited" -lt "$slow_delay" ]; do
            sleep 2
            waited=$((waited + 2))
            running || exit 0
        done
    fi
    running || exit 0
    rm -f "$ram/session.verified" "$ram/session.media" "$ram"/session.*.new
done
