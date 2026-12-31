#!/bin/sh
# Invoked by the US SI adapter after dio_owner_exec acquires the session lock.
set -eu
root=/mnt/app/root/pcm4-wireless
unset LD_PRELOAD 2>/dev/null || :
# 0.7.14: one line per CarPlay child (the wired one starts after dio_owner_exec
# has stopped a live wireless child), for the wireless->wired switch. Mode and
# process ids only; never blocks the start.
echo "[carplay-child] start mode=${CARPLAY_DIO_OWNER_MODE:-?} pid=$$ si=${CP_SI_PARENT_PID:-}" \
    >> /tmp/carplay_wrapper.log 2>/dev/null || :

case "${CARPLAY_DIO_OWNER_MODE:-}" in
    wired)
        # The stock wired receiver with its own stock mdnsd (/var/run/mdnsd);
        # wireless uses pcm4ac-mdnsd (/var/run/mdnsw), so nothing is shared.
        [ "$#" -ne 0 ] || exec /mnt/app/eso/bin/apps/dio_manager
        exec /mnt/app/eso/bin/apps/dio_manager "$@"
        ;;
    wireless) ;;
    *) exit 78 ;;
esac

[ "${CARPLAY_DIO_OWNER_CLAIMED:-}" = 1 ] || exit 78
[ -n "${CP_SI_EPOCH:-}" ] && [ -n "${CP_SI_SESSION:-}" ] &&
    [ -n "${CP_SI_LINK:-}" ] && [ -n "${CP_SI_PARENT_PID:-}" ] || exit 78
[ -r /mnt/persist/pcm4-wireless/unit.env ] || exit 78
. /mnt/persist/pcm4-wireless/unit.env

export CP_MDNS_MANAGED=1
# 0.8.4-rc1: the wireless receiver registers with the wireless runtime's own
# responder (pcm4ac-mdnsd, uap0 only), not the stock one wired dio starts.
[ ! -f "$root/pcm4ac-mdnsd" ] || export DNSSD_UDS_PATH=/var/run/mdnsw/mdnsd
export LD_PRELOAD="$root/libcarplay_hook.so"
# A19: the hook's vehicle module answers the phone's VehicleStatus subscription
# (range, outside temperature, range warning) and adds PASCD from the HMI
# snapshot; until A19 the CN card never enabled it. vehicle-wireless.disabled
# switches it off. A21: motion (PAGCD/PAACD from the HMI's calibrated 200 ms
# means, at most once a second) is on by default; iap2-motion.disabled (the
# CarPlay settings page) or iap2-motion.rejected switch it off. A "signs=+-+"
# line in iap2-motion.enabled still flips axes (long, lat, yaw).
state=/mnt/persist/pcm4-wireless
if [ ! -f "$state/vehicle-wireless.disabled" ]; then
    export IAP2_VEHICLE_STATUS=on IAP2_VEHICLE_SPEED=on
    if [ ! -f "$state/iap2-motion.disabled" ] && [ ! -f "$state/iap2-motion.rejected" ]; then
        export IAP2_VEHICLE_MOTION=on
        v=$(sed -n 's/^signs=\([+-][+-][+-]\)$/\1/p' "$state/iap2-motion.enabled" 2>/dev/null | sed -n 1p) || v=
        [ -z "$v" ] || export CP_MOTION_SIGNS="$v"
    fi
fi
# Alt Screen: the wired-only PCM4 hook, rebuilt to take the paired stream-111
# key from libcarplay_hook. Without the card copy, or with Alt Screen
# switched off, the wireless receiver runs exactly as before.
if [ -f /mnt/app/root/pcm4-projection/enabled ] && [ -f "$root/libpcm4-carplay.so" ]; then
    LD_PRELOAD="$LD_PRELOAD:$root/libpcm4-carplay.so"
fi
[ "$#" -ne 0 ] || exec "$root/wireless/dio_manager"
exec "$root/wireless/dio_manager" "$@"
