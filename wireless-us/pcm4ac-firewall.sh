#!/bin/sh
# PCM's saved profiles own the rules. The runtime checks the live readback.
set -eu
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
root=$prefix/mnt/app/root/pcm4-wireless
ram=$prefix/ramdisk/var/run/pcm4-wireless
state=$prefix/mnt/persist/pcm4-wireless
warning=$ram/pf-readback.warning
native_order=$root/pcm4ac-native-pf-order
network_ready=$prefix/tmp/dhcp.opts
status=0
case "${1:-}" in
    prepare)
        if [ -f "$native_order" ]; then
            echo 'Deferring CN live PF readback to wireless runtime after native network startup.'
            exit 0
        fi
        sh "$root/saved-readback.sh" prepare first || status=$?
        case "$status" in
            75|76)
                echo 'Saved firewall could not be verified yet. Retrying readback.'
                sleep 1
                [ ! -d "$ram/commit" ] || exit 1
                status=0
                sh "$root/saved-readback.sh" prepare retry || status=$?
                ;;
        esac
        ;;
    open|check)
        mode=$1
        [ "$mode" != check ] || mode=monitor
        if [ -f "$native_order" ] && [ ! -f "$network_ready" ]; then
            # CN normal startup writes dhcp.opts after WLAN and both PF loads.
            # Its presence establishes ordering, while pfctl verifies the rules.
            waited=0
            while [ "$mode" = open ] && [ ! -f "$network_ready" ] && [ "$waited" -lt 12 ]; do
                [ -f "$ram/active" ] && [ ! -f "$state/resetting" ] || exit 1
                sleep 1
                waited=$((waited + 1))
            done
            if [ ! -f "$network_ready" ]; then
                detail='CN native network startup has not reached /tmp/dhcp.opts. Live PF readback deferred.'
                status=75
            fi
        fi
        if [ "$status" = 0 ]; then
            detail=$(sh "$root/saved-readback.sh" "$mode" 2>&1) || status=$?
        fi
        if [ -n "$detail" ] && { [ "$status" != 75 ] || [ ! -f "$warning" ]; }; then
            echo "$detail" >&2
        fi
        ;;
    close) exec rm -f "$ram/filter.applied" "$warning" ;;
    *) exit 2 ;;
esac

case "$status" in
    0) rm -f "$warning" ;;
    75)
        if [ ! -f "$warning" ]; then
            echo 'WARNING: Live PF readback unavailable. Continuing with the saved profiles unverified.' >&2
            : > "$warning"
        fi
        ;;
    *) exit "$status" ;;
esac
