#!/bin/sh
# GEM launcher. Promotion runs independently of the GEM console.
set -eu
export PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin
export LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
unset LD_PRELOAD 2>/dev/null || :
unset PCM4_WIRELESS_ROOT_PREFIX 2>/dev/null || :
umask 077

card=${0%/*}
. "$card/qnx-tools.sh"
logs=$card/../pcm4-tests/logs
latest=$logs/wireless-install-latest.txt
action=${1-}
case "$action" in
    status)
        if [ -r "$latest" ]; then
            IFS= read -r name < "$latest"
            case "$name" in
                ''|*[!a-zA-Z0-9.-]*) echo 'Invalid wireless log name.'; exit 2 ;;
            esac
            echo "SD1: pcm4-tests/logs/$name"
            tail -n 25 "$logs/$name"
        else
            echo 'No wireless Install action recorded on this card.'
        fi
        exit 0
        ;;
    backup|test|install|reset|firewall-restore|collect) ;;
    *) exit 2 ;;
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
        [ "$action" != install ] || exit 2
        dispatch
        exit "$?"
    fi
fi

run_action() {
    result=0
    dispatch || result=$?
    echo "Wireless $action finished (exit=$result)."
    return "$result"
}

if [ "$action" = install ]; then
    pointer=$latest.$$
    if ! echo "$name" > "$pointer" || ! mv -f "$pointer" "$latest"; then
        echo 'Cannot publish Wireless Install status on SD1.'
        exit 2
    fi
    trap '' 1
    run_action </dev/null >> "$log" 2>&1 &
    echo 'Wireless Install started. Open Wireless Install status for the result.'
    echo "SD1: pcm4-tests/logs/$name"
else
    result=0
    run_action </dev/null >> "$log" 2>&1 || result=$?
    cat "$log"
    echo "SD1: pcm4-tests/logs/$name"
    exit "$result"
fi
