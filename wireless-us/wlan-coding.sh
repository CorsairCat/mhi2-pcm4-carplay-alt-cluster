#!/bin/sh
# WLAN coding utility (GEM Advanced: "WLAN coding - status" / "Enable WLAN coding").
#   wlan-coding.sh status | enable
# Runs on MMX (entry.sh dispatch). Uses only the stock persistence tools of the
# unit (/eso/bin/apps/pc, /eso/bin/dumb_persistence_reader). The values are the
# ones M.I.B.'s "wlan -a 1" (MIB-Wiki, GPL-2.0; same tool on the Porsche MU1476
# AIO) writes; this script re-implements it: read first, change nothing when the
# coding is already on, commit, read back, and leave the restart to the user.
set -u
export PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin
export LD_LIBRARY_PATH=/mnt/app/root/lib-target:/mnt/eso/lib:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
export IPL_CONFIG_DIR=/etc/eso/production
unset LD_PRELOAD 2>/dev/null || :

mode=${1-}
case "$mode" in status|enable) ;; *) echo 'Usage: wlan-coding.sh status|enable'; exit 2 ;; esac

prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
pc=
for c in "$prefix/eso/bin/apps/pc" "$prefix/mnt/app/eso/bin/apps/pc"; do
    [ -x "$c" ] && { pc=$c; break; }
done
reader=
for c in "$prefix/eso/bin/dumb_persistence_reader" "$prefix/mnt/app/eso/bin/dumb_persistence_reader"; do
    [ -x "$c" ] && { reader=$c; break; }
done
if [ -z "$pc" ]; then
    echo 'REFUSED: the stock persistence tool (eso/bin/apps/pc) is missing. Nothing changed.'
    exit 2
fi

# The three WLAN values of M.I.B. "wlan -a": two ints and one coding bit
# (namespace 0, key 0xC0020154, byte 8 bit 2).
KEYS='i:0:0x50186008 i:28442848:514 b:0:3221356628:8.2'

# Last whitespace-separated token of pc's answer (the value, "1" or "01").
value_of() {
    out=$("$pc" "$1" 2>/dev/null) || { echo '?'; return 0; }
    last=?
    for t in $out; do last=$t; done
    echo "$last"
}
is_on() {
    case "$1" in 1|01|0x1|0x01|00000001) return 0 ;; *) return 1 ;; esac
}
show() {
    all=1
    for k in $KEYS; do
        v=$(value_of "$k")
        echo "  $k = $v"
        is_on "$v" || all=0
    done
    return $((1 - all))
}

echo 'WLAN coding (values of M.I.B. wlan -a 1):'
if [ -n "$reader" ]; then
    echo '  coding record 0/4101:'
    "$reader" 0 4101 2>/dev/null | sed -n '1,6p' | sed 's/^/    /'
fi
if show; then
    echo 'WLAN coding is ON.'
    [ "$mode" = enable ] && echo 'Nothing changed. Switch Wi-Fi on: PHONE > OPT > Set phone > Wi-Fi settings.'
    exit 0
fi
if [ "$mode" = status ]; then
    echo 'WLAN coding is OFF (or partly off). Advanced > Enable WLAN coding switches it on.'
    exit 0
fi

echo 'Enabling WLAN coding.'
failed=0
for k in $KEYS; do
    "$pc" "$k" 1 >/dev/null 2>&1 || { echo "  write $k failed"; failed=1; }
done
# Commit: M.I.B. ends every persistence change with this write.
"$pc" b:0:1 0 >/dev/null 2>&1 || { echo '  commit failed'; failed=1; }
sync
echo 'Read back:'
if show && [ "$failed" = 0 ]; then
    echo 'DONE: WLAN coding is ON. Restart the PCM (hold the power button about 10 s),'
    echo 'then switch Wi-Fi on: PHONE > OPT > Set phone > Wi-Fi settings.'
    exit 0
fi
echo 'FAILED: the WLAN coding did not read back as on. Restart the PCM and run'
echo 'Advanced > WLAN coding - status; send the pcm4ac-kit/logs folder if it stays off.'
exit 1
