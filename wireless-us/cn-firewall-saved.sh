#!/bin/sh
# PCM's saved profiles own the rules. This runtime only verifies them.
set -eu
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
root=$prefix/mnt/app/root/pcm4-wireless
ram=$prefix/ramdisk/var/run/pcm4-wireless
case "${1:-}" in
    prepare)
        status=0
        sh "$root/saved-readback.sh" prepare || status=$?
        [ "$status" = 75 ] || exit "$status"
        echo 'Saved firewall is not loaded yet. Retrying readback.'
        sleep 1
        [ ! -d "$ram/commit" ] || exit 1
        exec sh "$root/saved-readback.sh" prepare
        ;;
    open) exec sh "$root/saved-readback.sh" open ;;
    check) exec sh "$root/saved-readback.sh" check >/dev/null ;;
    close) rm -f "$ram/filter.applied" ;;
    *) exit 2 ;;
esac
