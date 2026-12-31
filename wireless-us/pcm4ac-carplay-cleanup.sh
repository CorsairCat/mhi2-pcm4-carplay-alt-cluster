#!/bin/sh
# 0.8.3: SI's CarPlay cleanup script, for this boot only.
#
# After every CarPlay child ends, SI runs its children.carplay cleanupScript,
# /etc/scripts/carplay_cleanup.sh (the same file on every PCM4 image we have).
# It ends with "slay -f -s SIGTERM -m name mdnsd", which also stops the
# wireless runtime's mDNS responder: wireless discovery is lost right after a
# wired session (the libpcm4-mdns-guard.so preload only covers wired dio's
# own stop).
#
# "link" (runtime.sh, once per wireless boot): copy the live stock script and
# this script to RAM and lay a process-manager link (ln -sP, not stored on
# flash) from the stock path to our copy. Only over a script that still has
# the stock "slay ... mdnsd" line; anything else is left as is.
# Without an argument (SI's cleanup): while the wireless runtime named in
# /tmp/carplay_mdns_managed is alive, the stock script is skipped (logged to
# /tmp/carplay_wrapper.log); otherwise the saved stock copy runs as before.
# Kill switch: /mnt/persist/pcm4-wireless/cleanup-overlay.disabled (no link).
exec </dev/null
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
root=$prefix/mnt/app/root/pcm4-wireless
state=$prefix/mnt/persist/pcm4-wireless
dir=$prefix/ramdisk/var/run/pcm4-wireless/cleanup
target=${PCM4_CARPLAY_CLEANUP:-$prefix/etc/scripts/carplay_cleanup.sh}
link_cmd=${PCM4_CLEANUP_LINK:-ln -sP}
marker=${CP_MDNS_MARKER:-$prefix/tmp/carplay_mdns_managed}
wlog=${WLOG:-$prefix/tmp/carplay_wrapper.log}
overlay=$dir/carplay_cleanup.sh
stock=$dir/carplay_cleanup.stock.sh

# The unit has no cmp, printf or tr: awk compares.
same_file() {
    [ -f "$1" ] && [ -f "$2" ] || return 1
    awk 'NR == FNR { a[FNR] = $0; n = FNR; next }
         { if (!(FNR in a) || a[FNR] != $0) exit 1; m = FNR }
         END { exit (m == n) ? 0 : 1 }' "$1" "$2" 2>/dev/null
}

# The stock script: a small file with an uncommented slay of mdnsd.
stock_shape() {
    [ -f "$1" ] || return 1
    awk 'length($0) > 400 { bad = 1 }
         /^[ \t]*slay[ \t].*mdnsd/ { slay = 1 }
         END { exit (NR > 0 && NR < 80 && slay && !bad) ? 0 : 1 }' "$1" 2>/dev/null
}

lay_link() {
    if [ -f "$state/cleanup-overlay.disabled" ]; then
        echo "CarPlay cleanup overlay off (cleanup-overlay.disabled); stock cleanup kept."
        return 0
    fi
    [ -f "$root/pcm4ac-carplay-cleanup.sh" ] || {
        echo "CarPlay cleanup overlay missing from the payload; stock cleanup kept."
        return 0
    }
    if same_file "$target" "$overlay"; then
        echo "CarPlay cleanup overlay already active this boot."
        return 0
    fi
    stock_shape "$target" || {
        echo "CarPlay cleanup script is not the known stock script; left as is."
        return 0
    }
    mkdir -p "$dir" 2>/dev/null &&
        cp "$target" "$stock.tmp" 2>/dev/null && same_file "$target" "$stock.tmp" &&
        cp "$root/pcm4ac-carplay-cleanup.sh" "$overlay.tmp" 2>/dev/null &&
        chmod 755 "$stock.tmp" "$overlay.tmp" &&
        mv -f "$stock.tmp" "$stock" && mv -f "$overlay.tmp" "$overlay" || {
        rm -f "$stock.tmp" "$overlay.tmp" 2>/dev/null
        echo "CarPlay cleanup overlay could not be copied to RAM; stock cleanup kept."
        return 0
    }
    $link_cmd "$overlay" "$target" 2>/dev/null || {
        echo "CarPlay cleanup overlay link failed; stock cleanup kept."
        return 0
    }
    if same_file "$target" "$overlay"; then
        echo "CarPlay cleanup overlay active (the wireless mDNS responder survives the end of a wired session)."
    else
        echo "CarPlay cleanup overlay did not take; stock cleanup kept."
    fi
}

if [ "${1:-}" = link ]; then
    lay_link
    exit 0
fi

owner=$(sed -n 1p "$marker" 2>/dev/null) || owner=
case $owner in ''|*[!0-9]*) owner= ;; esac
if [ -n "$owner" ] && kill -0 "$owner" 2>/dev/null; then
    echo "[cleanup] CarPlay cleanup: mDNS responder of wireless runtime pid=$owner left running" >> "$wlog" 2>/dev/null
    exit 0
fi
[ -f "$stock" ] || exit 0
exec sh "$stock"
