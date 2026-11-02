#!/bin/sh
# First GEM entry point: record progress before uname, Qnet dispatch or tests.
base=/net/mmx/fs/sda0/pcm4-tests
export PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/media/gracenote/bin:/mnt/app/armle/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin
export LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
unset LD_PRELOAD
action=${1-}
case "$action" in
  ''|*[!a-z0-9-]*) echo 'Invalid PCM4 action'; exit 2 ;;
esac
if [ "$action" = remount ]; then
    /bin/sh "$base/sd-rw.sh"
    exit "$?"
fi
if [ "$action" = sdcheck ]; then
    echo 'Running SD error-code check; no saved log required.'
    "$base/sdprobe.exe" "${base%/*}"
    exit "$?"
fi
entry="$base/entry-$action.txt"
echo "PCM4 menu entry: $action"
remounted=no
if write_error=$( (echo "PCM4 menu entry reached: $action" > "$entry") 2>&1); then
    :
else
    echo "$write_error"
    echo 'Requesting writable SD mount, as in the supplied M.I.B. launcher...'
    if mount_error=$(mount -uw "${base%/*}" 2>&1); then
        remounted=yes
    else
        echo "$mount_error"
        echo 'Cannot make SD writable; no tests started.'
        exit 2
    fi
    if ! echo "PCM4 menu entry reached: $action" > "$entry"; then
        echo "Cannot create $entry after SD mount update; no tests started."
        echo 'Path and permissions:'
        ls -ld "${base%/*}" "$base"
        exit 2
    fi
fi
{
    echo 'Menu revision: r8-menu20'
    echo "SD writable-mount retry: $remounted"
    echo 'Current node:'
    uname -a
    echo 'Command lookup:'
    command -v sh
    command -v on
    command -v uname
    command -v mkdir
    if [ "$action" = diagnostic ]; then
        echo 'ENTRY PASS: shell executed and SD1 log is writable. No tests run.'
        result=0
    else
        echo "Starting dispatcher: $action"
        if [ "$action" = commandcheck ]; then
            /bin/sh -x "$base/check-commands.sh"
        elif [ "$action" = stage0 ]; then
            if /bin/sh -x "$base/check-commands.sh"; then
                /bin/sh -x "$base/action.sh" "$action"
            else
                check_result=$?
                echo "Command check failed: exit=$check_result; no native tests started."
                (exit "$check_result")
            fi
        else
            /bin/sh "$base/action.sh" "$action"
        fi
        result=$?
        echo "Dispatcher returned: exit=$result"
    fi
} >> "$entry" 2>&1
cat "$entry"
echo "Saved: $entry"
echo 'Finished; use Back to return.'
exit "$result"
