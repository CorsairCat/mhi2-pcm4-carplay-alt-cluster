#!/bin/sh
# GEM launcher. Promotion and the one-press CarPlay actions (carplay.sh) run
# independently of the GEM console.
set -eu
export PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin
export LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
unset LD_PRELOAD 2>/dev/null || :
unset PCM4_WIRELESS_ROOT_PREFIX 2>/dev/null || :
umask 077

card=${0%/*}
. "$card/qnx-tools.sh"
logs=$card/../pcm4ac-kit/logs
latest=$logs/wireless-install-latest.txt
action=${1-}
case "$action" in
    status)
        if [ -r "$latest" ]; then
            IFS= read -r name < "$latest"
            case "$name" in
                ''|*[!a-zA-Z0-9.-]*) echo 'Invalid wireless log name.'; exit 2 ;;
            esac
            echo "SD1: pcm4ac-kit/logs/$name"
            tail -n 25 "$logs/$name"
            # The action runs in the background; without its last line it is
            # still working, not stuck.
            grep -q 'finished (exit=' "$logs/$name" 2>/dev/null ||
                echo 'STILL RUNNING: open Last action result again in 30 seconds.'
        else
            echo 'No install, upgrade or restore recorded on this card.'
        fi
        exit 0
        ;;
    backup|test|install|reset|firewall-restore|collect) ;;
    wlan-status|wlan-enable) ;;
    apps-status|apps-install|apps-off|apps-on|apps-remove) ;;
    carplay-install|carplay-alt-only|carplay-restore|carplay-status) ;;
    *) exit 2 ;;
esac
# Actions that keep running in the background if GEM closes the screen.
case "$action" in
    install|carplay-install|carplay-alt-only|carplay-restore) background=1 ;;
    *) background=0 ;;
esac

dispatch() {
    [ "$(uname -s)" = QNX ] || { echo 'QNX required.'; return 2; }
    if [ -f /usr/apps/MIBRoot ]; then
        [ "${1-}" != --mmx ] || { echo 'MMX dispatch failed.'; return 2; }
        echo 'Dispatching to MMX.'
        on -f mmx /bin/sh "$card/entry.sh" "$action" --mmx
    else
        echo 'Starting wireless action on MMX.'
        if [ "$action" = collect ]; then
            /bin/sh "$card/collect-evidence.sh"
        elif [ "${action#apps-}" != "$action" ]; then
            /bin/sh "$card/pcm4ac-apps.sh" "${action#apps-}"
        elif [ "${action#wlan-}" != "$action" ]; then
            /bin/sh "$card/wlan-coding.sh" "${action#wlan-}"
        elif [ "${action#carplay-}" != "$action" ]; then
            /bin/sh "$card/carplay.sh" "${action#carplay-}"
        else
            /bin/sh "$card/manage.sh" "$action"
        fi
    fi
}

if [ "${2-}" = --mmx ]; then
    dispatch --mmx
    exit "$?"
fi

echo "GEM reached wireless action: $action."
name=wireless-$action-$(card_stamp)-$$.txt
log=$logs/$name
open_log() {
    mkdir -p "$logs" && echo "GEM reached: $action" > "$log"
}
if ! open_log 2>/dev/null; then
    echo 'Trying to remount SD1 writable for the action log.'
    if ! mount -uw "${card%/*}" || ! open_log; then
        echo 'Cannot write the action log to SD1.'
        [ "$background" = 0 ] || exit 2
        dispatch
        exit "$?"
    fi
fi

run_action() {
    result=0
    dispatch || result=$?
    echo "Action $action finished (exit=$result)."
    return "$result"
}

if [ "$background" = 1 ]; then
    pointer=$latest.$$
    if ! echo "$name" > "$pointer" || ! mv -f "$pointer" "$latest"; then
        echo 'Cannot publish the action result on SD1.'
        exit 2
    fi
    # GEM may end the script's process group with HUP or TERM once the
    # launcher returns; signals ignored here stay ignored in every child.
    (trap '' 1 15; run_action) </dev/null >> "$log" 2>&1 &
    echo 'Started. Waiting for the result (up to 5 minutes). Do not remove the SD card.'
    # The job keeps running in the background if GEM closes this screen; the
    # wait only shows the result here so Last action result is not needed.
    waited=0
    while [ "$waited" -lt 300 ] && ! grep -q 'finished (exit=' "$log" 2>/dev/null; do
        sleep 2
        waited=$((waited + 2))
    done
    cat "$log"
    grep -q 'finished (exit=' "$log" 2>/dev/null ||
        echo 'STILL RUNNING: open Advanced, Last action result in a minute.'
    echo "SD1: pcm4ac-kit/logs/$name"
else
    result=0
    run_action </dev/null >> "$log" 2>&1 || result=$?
    cat "$log"
    echo "SD1: pcm4ac-kit/logs/$name"
    exit "$result"
fi
