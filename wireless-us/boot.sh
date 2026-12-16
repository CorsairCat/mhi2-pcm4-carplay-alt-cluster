#!/bin/sh
# Called by the two installed service dispatchers. The decision lives in RAM.
set -eu
export PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin:/mnt/app/armle/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin:${PATH:-}
root=${PCM4_WIRELESS_ROOT_PREFIX:-}/mnt/app/root/pcm4-wireless
state=${PCM4_WIRELESS_ROOT_PREFIX:-}/mnt/persist/pcm4-wireless
ram=${PCM4_WIRELESS_ROOT_PREFIX:-}/ramdisk/var/run/pcm4-wireless
service=$1
shift
case "$service" in btstack|smartphone_integrator) ;; *) exit 2 ;; esac

commit_cn_boot() {
    # Either the preflight takes ownership or a service that timed out
    # selects wired for both. Late preflight can only leave an empty anchor.
    if mkdir "$ram/commit" 2>/dev/null; then
        if [ "$1" = wireless ] && [ ! -f "$state/resetting" ]; then
            : > "$ram/active"
        fi
        : > "$ram/decided"
    fi
}

claim_boot() {
    [ -d "$state" ] && [ -d "${ram%/*}" ] || return 1
    if mkdir "$ram" 2>/dev/null; then
        wanted=0
        if [ -f "$state/enabled" ]; then
            wanted=1
            if [ -f "$root/cn-firewall-saved.sh" ]; then
                if : > "$ram/firewall.saved"; then
                    echo 'Firewall mode for this boot: saved profiles.' >> "$ram/runtime.log"
                else
                    wanted=0
                fi
            fi
        elif [ -f "$state/trial.pending" ] &&
            mv -f "$state/trial.pending" "$state/trial.consumed" && sync; then
            wanted=1
        fi
        if [ -f "$root/cn-firewall.sh" ]; then
            if [ "$wanted" = 1 ] && [ ! -f "$state/resetting" ] &&
                [ -x "$root/wireless/btstack" ] && [ -x "$root/wireless/smartphone_integrator" ] &&
                [ -x "$root/si_startup" ] && [ -x "$root/runtime.sh" ] &&
                sh "$root/cn-firewall.sh" prepare >> "$ram/runtime.log" 2>&1; then
                commit_cn_boot wireless
            else
                commit_cn_boot wired
            fi
        elif [ "$wanted" = 1 ]; then
            : > "$ram/active"
        fi
        [ -f "$root/cn-firewall.sh" ] || : > "$ram/decided"
    else
        wait_limit=5
        if [ -f "$root/saved-readback.sh" ] &&
            { [ ! -f "$root/cn-firewall-saved.sh" ] || [ -f "$state/enabled" ]; }; then
            # Saved PF prepare runs up to two attempts of a 3 s root read and a
            # 3 s anchor read, with a 1 s pause (13 s). Leave time to publish.
            wait_limit=15
        fi
        elapsed=0
        while [ ! -f "$ram/decided" ] && [ "$elapsed" -lt "$wait_limit" ]; do
            sleep 1
            elapsed=$((elapsed + 1))
        done
        if [ -f "$root/cn-firewall.sh" ] && [ ! -f "$ram/decided" ]; then
            echo "Peer boot decision still pending after ${wait_limit}s. Attempting wired fallback." >> "$ram/runtime.log" || :
            commit_cn_boot wired
            [ -f "$ram/decided" ] || sleep 1
        fi
    fi
    [ -f "$ram/decided" ] && [ -f "$ram/active" ] && [ ! -f "$state/resetting" ]
}

if claim_boot; then
    case "$service" in
        btstack) candidate=$root/wireless/btstack ;;
        smartphone_integrator)
            candidate=$root/si_startup
            if [ -x "$candidate" ] && [ -x "$root/runtime.sh" ] &&
                mkdir "$ram/runtime-started" 2>/dev/null; then
                "$root/runtime.sh" </dev/null >> "$ram/runtime.log" 2>&1 &
            fi
            ;;
    esac
    if [ -x "$candidate" ]; then
        [ "$#" -ne 0 ] || exec "$candidate"
        exec "$candidate" "$@"
    fi
fi

[ "$#" -ne 0 ] || exec "$root/wired/$service"
exec "$root/wired/$service" "$@"
