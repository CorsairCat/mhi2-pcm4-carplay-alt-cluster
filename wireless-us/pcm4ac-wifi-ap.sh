#!/bin/sh
# 0.7.3 hotspot tuning and Wi-Fi state log (wireless boots only).
#
# "start" (boot.sh, once per boot, in the background):
#   1. If /eso/telephone/start-ap.sh is exactly the stock script this payload
#      knows (pcm4ac-start-ap.stock, the same file on CN K0816, P1502, ER and
#      US), it copies pcm4ac-start-ap.sh to RAM and lays a process-manager link
#      (ln -sP, not stored on flash) from the stock path to that copy. From the
#      next hotspot start on, connectionmanager runs our copy: the stock steps,
#      but the WMM aggregation table also allows A-MPDU for video (TID 4/5).
#      The firmware takes the table only while no phone is on the hotspot, so
#      it must be set by start-ap.sh, before the hotspot starts.
#      Rebooting restores the stock script. Kill switch:
#      /mnt/persist/pcm4-wireless/wifi-ap.disabled (no link).
#   2. Then it only reads: when the hotspot starts, and 20 s after each phone
#      join, it logs the hotspot's TX power, 802.11d state and country, channel,
#      802.11n, 20/40 coexistence, retry limit, WMM, aggregation table, Block
#      Ack parameters, deep sleep and coexistence settings; it logs each change
#      in the number of phones and their signal strength. Never addresses,
#      names or passphrases; output is cut short and MAC-shaped text replaced.
#   3. 0.7.23: it writes "started" or "stopped" to $ram/wifi-ap/bss on each
#      hotspot change. The wireless daemon reads that file and stops dialling
#      the phone while the hotspot is off.
# Log: /ramdisk/var/run/pcm4-wireless/wifi-ap.log (bootcard wifi-ap.txt and
# collect-evidence). Times are seconds since this script started (boot.sh runs
# it when the first stock service is handed over, about 6 s after power-on).
set -u
umask 022
export PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin:/mnt/app/armle/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin:${PATH:-}
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
root=$prefix/mnt/app/root/pcm4-wireless
state=$prefix/mnt/persist/pcm4-wireless
ram=$prefix/ramdisk/var/run/pcm4-wireless
dir=$ram/wifi-ap
target=${PCM4_START_AP:-$prefix/eso/telephone/start-ap.sh}
link_cmd=${PCM4_WIFI_AP_LINK:-ln -sP}
U=${PCM4_UAPUTL:-/mnt/app/armle/sbin/uaputl}
poll=${PCM4_WIFI_AP_POLL:-5}
join_delay=${PCM4_WIFI_AP_JOIN_DELAY:-20}
start_wait=${PCM4_WIFI_AP_START_WAIT:-180}
# 0.7.15: a signal-only change is logged at most once per signal_every
# seconds; the phone count is logged at once (signal moves on every poll).
signal_every=${PCM4_WIFI_AP_SIGNAL_EVERY:-60}
max_snapshots=${PCM4_WIFI_AP_MAX_SNAPSHOTS:-30}
overlay=$dir/start-ap.sh
SECONDS=0

say() { echo "t+${SECONDS}s wifi-ap: $*"; }

# The unit has no cmp, printf or tr: awk compares.
same_file() {
    [ -f "$1" ] && [ -f "$2" ] || return 1
    awk 'NR == FNR { a[FNR] = $0; n = FNR; next }
         { if (!(FNR in a) || a[FNR] != $0) exit 1; m = FNR }
         END { exit (m == n) ? 0 : 1 }' "$1" "$2" 2>/dev/null
}

bss_started() {
    [ "$("$U" sys_cfg_bss_status 2>/dev/null)" = "BSS status = started" ]
}

# 0.7.23: the daemon reads this file (no Wi-Fi query of its own) and stops dialling
# the phone while the car has the hotspot off (ignition off, PCM still on).
bss_file=$dir/bss
mark_bss() {
    mkdir -p "$dir" 2>/dev/null
    echo "$1" > "$bss_file.tmp" 2>/dev/null && mv -f "$bss_file.tmp" "$bss_file" 2>/dev/null
}

lay_overlay() {
    if [ -f "$state/wifi-ap.disabled" ]; then
        say "wifi-ap.disabled: stock start-ap.sh kept"
        return 0
    fi
    [ -f "$root/pcm4ac-start-ap.sh" ] && [ -f "$root/pcm4ac-start-ap.stock" ] || {
        say "overlay files missing from the payload; stock start-ap.sh kept"
        return 0
    }
    if same_file "$target" "$root/pcm4ac-start-ap.sh"; then
        say "start-ap.sh already ours this boot"
        return 0
    fi
    same_file "$target" "$root/pcm4ac-start-ap.stock" || {
        say "start-ap.sh is not the known stock script; left as is"
        return 0
    }
    if bss_started; then
        say "hotspot already started before the overlay: this start used the stock table"
    fi
    mkdir -p "$dir" 2>/dev/null && cp "$root/pcm4ac-start-ap.sh" "$overlay.tmp" 2>/dev/null &&
        chmod 755 "$overlay.tmp" && mv -f "$overlay.tmp" "$overlay" || {
        rm -f "$overlay.tmp" 2>/dev/null
        say "cannot copy the overlay to RAM; stock start-ap.sh kept"
        return 0
    }
    $link_cmd "$overlay" "$target" 2>/dev/null || { say "link over start-ap.sh failed; stock kept"; return 0; }
    if same_file "$target" "$overlay"; then
        say "start-ap.sh overlay active (video aggregation table at each hotspot start)"
    else
        say "start-ap.sh overlay did not take; stock kept"
    fi
}

# One line from a command's output: blank runs squeezed, lines joined with
# " | ", anything shaped like a MAC address replaced, at most 240 characters.
one_line() {
    awk '{
        h = "[0-9A-Fa-f][0-9A-Fa-f]"
        gsub(h ":" h ":" h ":" h ":" h ":" h, "<mac>")
        gsub(/[ \t]+/, " "); sub(/^ /, ""); sub(/ $/, "")
        if ($0 != "") s = (s == "" ? $0 : s " | " $0)
    } END { print substr(s, 1, 240) }'
}

# Number of phones and their signal strength (never their addresses).
stations() {
    "$U" sta_list 2>/dev/null | awk '
        tolower($0) ~ /mac address/ { n++ }
        tolower($0) ~ /rssi/ { v = $0; gsub(/[^-0-9]/, " ", v)
                               if (split(v, f, " ") > 0) r = r (r == "" ? "" : ",") f[1] }
        END { print n + 0 " " (r == "" ? "-" : r) }'
}

snapshots=0
snapshot() {
    [ "$snapshots" -lt "$max_snapshots" ] || return 0
    snapshots=$((snapshots + 1))
    say "state ($1):"
    for cmd in sys_cfg_tx_power sys_cfg_80211d sys_cfg_channel sys_cfg_11n sys_cfg_2040_coex \
        sys_cfg_retry_limit sys_cfg_wmm aggrpriotbl addbapara deepsleep coex_config; do
        echo "  $cmd: $("$U" "$cmd" 2>&1 | one_line)"
    done
}

watch_hotspot() {
    waited=0
    until bss_started; do
        if [ "$waited" -ge "$start_wait" ]; then
            say "hotspot not started after ${start_wait}s; watching anyway"
            break
        fi
        sleep 2
        waited=$((waited + 2))
    done
    bss_started && snapshot "hotspot started"
    was_up=1
    bss_started || was_up=0
    if [ "$was_up" = 1 ]; then mark_bss started; else mark_bss stopped; fi
    last=""
    said_at=0
    while :; do
        up=1
        bss_started || up=0
        if [ "$up" != "$was_up" ]; then
            if [ "$up" = 1 ]; then
                mark_bss started
                snapshot "hotspot restarted"
            else
                mark_bss stopped
                say "hotspot stopped"
            fi
            was_up=$up
        fi
        now=$(stations)
        old_n=${last%% *}
        if [ "${now%% *}" != "$old_n" ] || { [ "$now" != "$last" ] && [ $((SECONDS - said_at)) -ge "$signal_every" ]; }; then
            say "phones on the hotspot: ${now%% *}, signal dBm: ${now#* }"
            last=$now
            said_at=$SECONDS
            if [ "${now%% *}" -gt 0 ] && { [ -z "$old_n" ] || [ "$old_n" = 0 ]; }; then
                sleep "$join_delay"
                snapshot "${join_delay}s after a phone joined"
                continue
            fi
        fi
        sleep "$poll"
    done
}

case "${1:-}" in
    start)
        lay_overlay
        [ "${PCM4_WIFI_AP_ONCE:-0}" = 1 ] && { bss_started && snapshot "hotspot started"; exit 0; }
        watch_hotspot
        ;;
    snapshot)
        snapshot "${2:-on request}"
        ;;
    *)
        echo "usage: pcm4ac-wifi-ap.sh start|snapshot [label]" >&2
        exit 2
        ;;
esac
