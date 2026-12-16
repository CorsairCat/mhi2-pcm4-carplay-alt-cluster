#!/bin/sh
# Invoked by the US SI adapter after dio_owner_exec acquires the session lock.
set -eu
root=/mnt/app/root/pcm4-wireless
unset LD_PRELOAD 2>/dev/null || :

case "${CARPLAY_DIO_OWNER_MODE:-}" in
    wired)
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
export LD_PRELOAD="$root/libcarplay_hook.so"
[ "$#" -ne 0 ] || exec "$root/wireless/dio_manager"
exec "$root/wireless/dio_manager" "$@"
