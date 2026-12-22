#!/bin/sh
# Bring up the WLAN side of the candidate under the SI-owned boot decision.
set -eu
root=/mnt/app/root/pcm4-wireless
verify=$root/pcm4-verify
. "$root/qnx-tools.sh"
ram=/ramdisk/var/run/pcm4-wireless
state=/mnt/persist/pcm4-wireless
export H="$root"
export CP_ENV_FILE="$state/unit.env"
export CARPLAY_SI_POLICY_PATH="$state/wireless_policy.conf"
export CP_WIRELESS_LOG=-
export LD_LIBRARY_PATH=/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
unset LD_PRELOAD 2>/dev/null || :
[ ! -f "$state/resetting" ] || exit 0
echo "$$" > "$ram/runtime.pid"
child=
filter_applied=0

finish() {
    if [ -n "$child" ]; then
        kill -TERM "$child" 2>/dev/null || true
        wait "$child" 2>/dev/null || true
    fi
    if [ "$filter_applied" -eq 1 ]; then restore_filter || true; fi
    rm -f "$ram/runtime.pid"
}
trap finish 0
trap 'exit 1' 1 2 15

pf=/mnt/app/armle/sbin/pfctl
[ -x "$pf" ] || pf=/armle/sbin/pfctl
original=$ram/filter.wired
candidate=$ram/filter.wireless
attempt=0
until "$pf" -sr > "$original" 2>/dev/null &&
    awk -f "$root/filter.awk" "$original" > "$candidate"; do
    [ ! -f "$state/resetting" ] || exit 0
    attempt=$((attempt + 1))
    [ "$attempt" -lt 30 ] || exit 78
    sleep 2
done
"$pf" -n -R -f "$candidate" &&
    "$pf" -R -f "$candidate" || exit 78

# Limit recovery to the filter rules this process replaced. If another
# service selects a new profile, preserve its rules and let the next boot
# establish the baseline again.
"$pf" -sr > "$ram/filter.applied" || exit 78
restore_filter() {
    "$pf" -sr > "$ram/filter.current" &&
        files_match "$ram/filter.current" "$ram/filter.applied" &&
        "$pf" -R -f "$original" && rm -f "$ram/filter.applied"
}
filter_applied=1

attempt=0
while [ -f "$ram/active" ] && [ ! -f "$state/resetting" ]; do
    result=0
    "$root/wireless_si_runtime.sh" &
    child=$!
    while kill -0 "$child" 2>/dev/null; do
        [ ! -f "$state/resetting" ] || exit 0
        sleep 1
    done
    wait "$child" || result=$?
    child=
    case "$result" in
        75|76)
            attempt=$((attempt + 1))
            [ "$attempt" -lt 30 ] || exit "$result"
            ;;
        *) exit "$result" ;;
    esac
done
