#!/bin/sh
# Separate Stage6 entry point; the Stage5 launcher/dispatcher are unchanged.
base=/net/mmx/fs/sda0/pcm4-tests
export PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/media/gracenote/bin:/mnt/app/armle/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin
export LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
unset LD_PRELOAD
action=${1-}
case "$action" in *[!a-z0-9-]*|stage6-|stage7-) exit 2 ;; stage6-*|stage7-*) ;; *) exit 2 ;; esac
entry=$base/entry-$action.txt
if ! (echo "Stage6 menu reached: $action" > "$entry") 2>/dev/null; then
    mount -uw "${base%/*}" || exit 2
    echo "Stage6 menu reached: $action" > "$entry" || exit 2
fi
{
    echo 'Stage6 DB / Stage7 CAR page candidate.'
    /bin/sh "$base/stage6/dispatch.sh" "$action"
    result=$?
    echo "Stage6 dispatcher exit=$result"
} >> "$entry" 2>&1
cat "$entry"
echo "Saved: $entry"
exit "$result"
