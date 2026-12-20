#!/bin/sh
# Blind recovery, for a car whose centre screen is dark. Started either by the
# one row of the recovery card's GEM screen, or by inserting the card
# (SwdlAutoRun: Launcher/stuff.sh runs it with --wait). It:
#   1. saves the HMI status files of this boot (pcm4-tests/logs/recover-*),
#   2. collects the usual evidence (collect-evidence.sh),
#   3. restores stock (carplay.sh restore: wireless, then wired files).
# Autorun starts in the update (SWDL) boot, after the unit restarts: there it
# restores before collecting evidence, and steps 1-2 see that boot, not the
# dark one.
# Runs once per card: a later start only reports the earlier run.
#   recover.sh [recover|rehearse] [--wait]
#     rehearse  writes one marker file and changes nothing else
#     --wait    autorun: disarm Swdlautorun.txt first, run in the foreground
#               (the update would otherwise end, and may restart the unit,
#               while the restore is still running)
set -u
export PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin
export LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
unset LD_PRELOAD 2>/dev/null || :
unset PCM4_WIRELESS_ROOT_PREFIX 2>/dev/null || :
umask 077

card=${0%/*}
. "$card/qnx-tools.sh"
logs=$card/../pcm4-tests/logs
sd=${card%/*}
mode=${1-recover}
case "$mode" in recover|rehearse) ;; *) exit 2 ;; esac
[ $# -eq 0 ] || shift
wait_mode= on_mmx=
for arg in "$@"; do
    case $arg in --wait) wait_mode=1 ;; --mmx) on_mmx=1 ;; *) exit 2 ;; esac
done
trigger=gem
[ -z "$wait_mode" ] || trigger=autorun

# GEM and the update both run scripts on MIBRoot; the work belongs on MMX
# like entry.sh.
if [ -z "$on_mmx" ] && [ -f /usr/apps/MIBRoot ]; then
    echo 'Dispatching to MMX.'
    if [ -n "$wait_mode" ]; then
        exec on -f mmx /bin/sh "$card/recover.sh" "$mode" --wait --mmx
    fi
    exec on -f mmx /bin/sh "$card/recover.sh" "$mode" --mmx
fi

# mkdir -p succeeds on an existing folder of a read-only card, so probe with
# a write, and remount if it fails. 0.6.14: a card the unit still has
# read-only (seen at 1-2 s after start, writable by minute 2) is retried every
# 5 s for up to 120 s before giving up.
sd_writable() {
    mkdir -p "$logs" 2>/dev/null && : > "$logs/.write-probe" 2>/dev/null &&
        rm -f "$logs/.write-probe"
}
waited=0
until sd_writable || { mount -uw "$sd" 2>/dev/null; sd_writable; }; do
    if [ "$waited" -ge 120 ]; then
        echo 'Cannot write to SD1 (read-only for 120 s).'
        exit 2
    fi
    [ "$waited" -gt 0 ] || echo 'SD1 is read-only for now; retrying every 5 s for up to 120 s.'
    sleep 5
    waited=$((waited + 5))
done
[ "$waited" = 0 ] || echo "SD1 writable after ${waited} s."

# Autorun only: rename the trigger before anything else, or every later boot
# with this card in would start the update again.
if [ -n "$wait_mode" ] && [ -f "$sd/Swdlautorun.txt" ]; then
    if mv -f "$sd/Swdlautorun.txt" "$sd/_Swdlautorun.txt" 2>/dev/null; then
        echo 'autorun disarmed (Swdlautorun.txt -> _Swdlautorun.txt)'
    else
        echo 'autorun disarm FAILED'
    fi
    echo "autorun $mode reached at $(card_stamp)" >> "$logs/autorun-runs.txt"
    sync
fi

if [ "$mode" = rehearse ]; then
    echo "rehearsal reached the action ($trigger); nothing changed" > "$logs/recover-rehearsal-OK.txt"
    sync
    echo 'REHEARSAL OK: pcm4-tests/logs/recover-rehearsal-OK.txt'
    exit 0
fi

# Once per card. mkdir is the lock: a second start while running, or after,
# does nothing.
if ! mkdir "$logs/recover.lock" 2>/dev/null; then
    echo 'Recovery already ran or is running from this card.'
    [ ! -f "$logs/recover-latest.txt" ] || tail -n 5 "$logs/recover-latest.txt"
    exit 0
fi

stamp=$(card_stamp)
out=$logs/recover-$stamp-$$
log=$out.txt
mkdir -p "$out"
echo "${log##*/}" > "$logs/recover-latest.txt"

# Our own status files only (no VIN, phone, network or route data).
snapshot() {
    for f in pcm4-hmi-health.txt pcm4-hmi.log pcm4-db-health pcm4-stage7-health \
        pcm4-flags-state pcm4-db-settings-a pcm4-db-settings-b pcm4-cluster-ready \
        pcm4-cluster-ready.next pcm4-db-response pcm4-cluster-zoom.log pcm4-rgd.log; do
        if [ -f "/tmp/$f" ] && [ ! -L "/tmp/$f" ]; then
            cat "/tmp/$f" > "$out/$f" 2>/dev/null
            echo "copied /tmp/$f"
        else
            echo "absent /tmp/$f"
        fi
    done
    for f in pcm4-cluster-disable pcm4-renderer-stop; do
        if [ -e "/tmp/$f" ]; then echo "present /tmp/$f"; else echo "absent /tmp/$f"; fi
    done
    for f in enabled autostart stage6-db-enabled stage7-page-enabled initialize-settings; do
        if [ -e "/mnt/app/root/pcm4-projection/$f" ]; then
            echo "present pcm4-projection/$f"
        else
            echo "absent pcm4-projection/$f"
        fi
    done
    echo '== boot-time SD card check (pcm4-bootcard.sh)'
    if [ -f /ramdisk/var/run/pcm4-bootcard/result.txt ]; then
        tail -n 40 /ramdisk/var/run/pcm4-bootcard/result.txt | cut -c 1-200
    else
        echo 'no result this boot'
    fi
    echo '== /tmp pcm4 names'
    ls -l /tmp 2>/dev/null | grep pcm4
    echo '== uptime'
    uptime 2>/dev/null || :
}

# Autorun runs inside the update (SWDL) boot, after the unit has restarted:
# the dark boot's state is gone and the update stops the script at 300 s, so
# the restore goes first there.
evidence() {
    echo "== evidence at $(card_stamp)"
    /bin/sh "$card/collect-evidence.sh" || echo "evidence collection exit=$?"
}
restore() {
    echo "== restore stock at $(card_stamp)"
    result=0
    /bin/sh "$card/carplay.sh" restore || result=$?
    sync
}
recovery() (
    trap '' 1 15
    echo "Blind recovery started ($trigger) at $(card_stamp)."
    echo "== HMI status of this boot at $(card_stamp)"
    snapshot
    if [ -n "$wait_mode" ]; then
        restore
        evidence
    else
        evidence
        restore
    fi
    sync
    echo "Recovery finished (restore exit=$result) at $(card_stamp). Restart the PCM."
)

if [ -n "$wait_mode" ]; then
    recovery </dev/null >> "$log" 2>&1
    tail -n 1 "$log"
    exit 0
fi
recovery </dev/null >> "$log" 2>&1 &
echo 'Started. Leave the car on for 5 minutes, then restart the PCM.'
exit 0
