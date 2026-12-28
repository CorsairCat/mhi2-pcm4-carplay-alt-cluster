#!/bin/sh
# PCM4 app framework (0.8.0), the root side. GPL-3.0-only.
#   pcm4ac-apps.sh status          GEM: installed apps and their state
#   pcm4ac-apps.sh install         GEM: install or update the apps on this card (pcm4-wireless/apps/)
#   pcm4ac-apps.sh off | on        GEM: switch every app off (kill switch) / allow them again
#   pcm4ac-apps.sh remove          GEM: remove every app, its settings and its data
#   pcm4ac-apps.sh wipe            the same, quietly (carplay.sh restore)
#   pcm4ac-apps.sh boot            once per boot (keeper): crash markers, SD kill switch
#   pcm4ac-apps.sh keep            keeper: apply the HMI's /tmp/pcm4ac-apps-request
#
# The HMI (local.pcm4.Pcm4acApps*) never writes /mnt/persist: it asks for every
# change in /tmp/pcm4ac-apps-request (lines below, last line "end"), and this
# script, run by the root keeper (pcm4ac-iap2-align.sh), applies them:
#   enabled ID 0|1 [WHY]   fails ID N   open ID STAMP   settled ID STAMP   closed ID
#   set ID KEY VALUE       put ID NAME SEQ               del ID NAME
# Every line is checked; a file with any other line is ignored whole. Only apps
# installed from a card (their folder exists) get state or data.
#
# Layout (Pcm4acAppsStore):
#   /mnt/persist/pcm4-apps/<id>/app.properties, app.jar
#   /mnt/persist/pcm4-apps/allowed.list     "<sha256> <id>", written by install only
#   /mnt/persist/pcm4-apps/off              kill switch
#   /mnt/persist/pcm4-apps/state/<id>.conf  enabled= fails= why=;  <id>.settings KEY=VALUE
#   /mnt/persist/pcm4-apps/state/<id>.open, <id>.settled   open-session markers
#   /mnt/persist/pcm4-apps-data/<id>/<name> app storage (16 files, 16 KB each, 64 KB per app)
# An SD card with pcm4-apps-off.txt in its root switches every app off for that boot.
#
# The unit's shell has no cmp, date, printf, rmdir or tr, and ksh aliases
# (stop, type, r, ...) cannot be function names: every function here is apps_*.
set -u
export PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin:${PATH:-}
umask 022

prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
apps=$prefix/mnt/persist/pcm4-apps
data=$prefix/mnt/persist/pcm4-apps-data
st=$apps/state
tmp=$prefix/tmp
req=$tmp/pcm4ac-apps-request
ramdata=$tmp/pcm4ac-apps-data
ram=$prefix/ramdisk/var/run/pcm4-wireless
last=$ram/apps-request.last
card=${0%/*}
max_apps=16
max_jar=524288
max_props=8192

apps_say() { echo "apps: $*"; }

# An app id: 1-24 of a-z 0-9 -, starting with a letter (Pcm4acAppsManifest.token).
apps_id_ok() {
    case "$1" in ''|*[!a-z0-9-]*|[!a-z]*) return 1 ;; esac
    [ "${#1}" -le 24 ] && [ "$1" != state ]
}

apps_size() { wc -c < "$1" 2>/dev/null | awk '{ print $1 + 0 }'; }

# Replaces or adds KEY=VALUE in a small text file (through FILE.new).
apps_conf_set() {
    file=$1 key=$2 value=$3
    { if [ -f "$file" ]; then awk -v k="$key=" 'index($0, k) != 1' "$file"; fi
      echo "$key=$value"; } > "$file.new" 2>/dev/null && mv -f "$file.new" "$file" 2>/dev/null ||
        { rm -f "$file.new" 2>/dev/null; return 1; }
}

apps_conf_get() {
    [ -f "$1" ] && awk -v k="$2=" 'index($0, k) == 1 { v = substr($0, length(k) + 1) } END { print v }' "$1" 2>/dev/null
}

apps_installed() {
    [ -d "$apps" ] || return 0
    for dir in "$apps"/*; do
        id=${dir##*/}
        apps_id_ok "$id" && [ -d "$dir" ] && [ ! -L "$dir" ] && [ -f "$dir/app.properties" ] && echo "$id"
    done
}

apps_digest() {
    if [ -n "$prefix" ]; then
        set -- $(shasum -a 256 "$1" 2>/dev/null)
        echo "${1-}"
    else
        "$card/pcm4-verify" "$1" 2>/dev/null
    fi
}

apps_free_kb() {
    df -k "$prefix/mnt/persist" 2>/dev/null | awk 'NR > 1 && $4 ~ /^[0-9]+$/ { v = $4 } END { print v }'
}

# ---------------- keeper ----------------

# One request file: checked whole, then applied line by line.
apps_keep() {
    [ -f "$req" ] && [ ! -L "$req" ] || return 0
    [ -d "$apps" ] || return 0
    mkdir -p "$ram" 2>/dev/null
    if [ -f "$last" ]; then
        awk 'NR == FNR { a[FNR] = $0; n = FNR; next } { if (!(FNR in a) || a[FNR] != $0) exit 1; m = FNR }
             END { exit (m == n) ? 0 : 1 }' "$req" "$last" 2>/dev/null && return 0
    fi
    size=$(apps_size "$req")
    [ "${size:-0}" -gt 0 ] && [ "$size" -le 8192 ] || { apps_say "request ignored: $size bytes"; cat "$req" > "$last" 2>/dev/null; return 0; }
    ok=$(awk '
        function id(s) { return s ~ /^[a-z][a-z0-9-]*$/ && length(s) <= 24 && s != "state" }
        function num(s) { return s ~ /^[0-9]+$/ && length(s) <= 12 }
        function tok(s) { return s ~ /^[A-Za-z0-9._-]+$/ && length(s) <= 32 }
        function file(s) { return s ~ /^[a-z0-9_-][a-z0-9._-]*$/ && length(s) <= 32 && index(s, "..") == 0 }
        { last = $0; n++ }
        $1 == "end" && NF == 1 { next }
        $1 == "enabled" && (NF == 3 || NF == 4) && id($2) && ($3 == "0" || $3 == "1") && (NF == 3 || ($4 ~ /^[a-z]+$/ && length($4) <= 12)) { next }
        ($1 == "fails" || $1 == "open" || $1 == "settled") && NF == 3 && id($2) && num($3) { next }
        $1 == "closed" && NF == 2 && id($2) { next }
        $1 == "set" && NF == 4 && id($2) && tok($3) && tok($4) { next }
        $1 == "put" && NF == 4 && id($2) && file($3) && num($4) { next }
        $1 == "del" && NF == 3 && id($2) && file($3) { next }
        { bad = 1 }
        END { print (bad || n > 120 || last != "end") ? 0 : 1 }' "$req" 2>/dev/null)
    if [ "$ok" != 1 ]; then
        # Still being written (no "end" yet) or not ours: look again next time.
        return 0
    fi
    cat "$req" > "$last.new" 2>/dev/null && mv -f "$last.new" "$last" 2>/dev/null
    mkdir -p "$st" 2>/dev/null
    applied=0
    while read -r verb id a b c; do
        [ "$verb" != end ] || break
        [ -d "$apps/$id" ] && [ ! -L "$apps/$id" ] || continue
        case $verb in
        enabled)
            [ "$(apps_conf_get "$st/$id.conf" enabled)" = "$a" ] && [ "$(apps_conf_get "$st/$id.conf" why)" = "$b" ] && continue
            apps_conf_set "$st/$id.conf" enabled "$a" && apps_conf_set "$st/$id.conf" why "$b" &&
                { [ "$a" = 0 ] || apps_conf_set "$st/$id.conf" fails 0; } && applied=$((applied + 1)) ;;
        fails)
            [ "$(apps_conf_get "$st/$id.conf" fails)" = "$a" ] ||
                { apps_conf_set "$st/$id.conf" fails "$a" && applied=$((applied + 1)); } ;;
        open|settled)
            { echo "$a" > "$st/$id.$verb"; } 2>/dev/null && applied=$((applied + 1)) ;;
        closed)
            rm -f "$st/$id.open" "$st/$id.settled" 2>/dev/null ;;
        set)
            [ "$(apps_conf_get "$st/$id.settings" "$a")" = "$b" ] ||
                { apps_conf_set "$st/$id.settings" "$a" "$b" && applied=$((applied + 1)); } ;;
        put)
            src=$ramdata/$id/$a
            [ -f "$src" ] && [ ! -L "$src" ] && [ ! -L "$ramdata/$id" ] && [ ! -L "$ramdata" ] || continue
            [ "$(apps_size "$src")" -le 16384 ] || continue
            mkdir -p "$data/$id" 2>/dev/null || continue
            # Limits as the HMI (Storage): 16 files, 64 KB per app.
            n=0 total=0
            for f in "$data/$id"/*; do
                [ -f "$f" ] && [ "${f##*/}" != "$a" ] || continue
                n=$((n + 1)); total=$((total + $(apps_size "$f")))
            done
            [ "$n" -lt 16 ] && [ $((total + $(apps_size "$src"))) -le 65536 ] || { apps_say "$id: storage full"; continue; }
            cat "$src" > "$data/$id/$a.new" 2>/dev/null && mv -f "$data/$id/$a.new" "$data/$id/$a" 2>/dev/null &&
                applied=$((applied + 1)) ;;
        del)
            [ ! -f "$data/$id/$a" ] || { rm -f "$data/$id/$a" 2>/dev/null && applied=$((applied + 1)); } ;;
        esac
    done < "$last"
    [ "$applied" = 0 ] || apps_say "request applied: $applied changes"
}

# Once per boot: an app open at the last restart that had not run 30 s is
# taken for the cause (switched off, why=crash); the markers are cleared.
apps_boot() {
    for d in "$prefix/fs/sda0" "$prefix/fs/sdb0"; do
        [ -f "$d/pcm4-apps-off.txt" ] && { : > "$tmp/pcm4ac-apps-off"; apps_say "SD kill switch: apps off for this boot"; } 2>/dev/null
    done
    [ -d "$st" ] || return 0
    for f in "$st"/*.open; do
        [ -f "$f" ] || continue
        id=${f##*/}; id=${id%.open}
        if apps_id_ok "$id" && [ -d "$apps/$id" ] && [ ! -f "$st/$id.settled" ]; then
            apps_conf_set "$st/$id.conf" enabled 0 && apps_conf_set "$st/$id.conf" why crash &&
                apps_say "an app was open at the last restart before it settled: switched off (crash)"
        fi
        rm -f "$f" "$st/$id.settled" 2>/dev/null
    done
}

# ---------------- GEM actions ----------------

apps_status() {
    n=0
    if [ -f "$apps/off" ]; then echo 'Apps: all switched off (Apps - switch all on allows them again).'
    else echo 'Apps: allowed (each app is still switched on or off on the CarPlay settings page).'; fi
    for id in $(apps_installed); do
        n=$((n + 1))
        v=$(awk -F= '$1 == "version" { print substr($2, 1, 16) }' "$apps/$id/app.properties" 2>/dev/null | sed -n '$p')
        e=$(apps_conf_get "$st/$id.conf" enabled); w=$(apps_conf_get "$st/$id.conf" why)
        sum=$(awk -v id="$id" '$2 == id { print substr($1, 1, 8) }' "$apps/allowed.list" 2>/dev/null)
        state=off; [ "$e" != 1 ] || state=on
        [ -z "$w" ] || state="$state ($w)"
        echo "  $id $v: $state, allow list ${sum:-missing}"
    done
    [ "$n" -gt 0 ] || echo '  No apps installed.'
    free=$(apps_free_kb)
    echo "Free space in /mnt/persist: ${free:-unknown} KB."
    k=0
    [ ! -f "$card/apps/apps.sha256" ] || k=$(awk 'END { print NR }' "$card/apps/apps.sha256")
    echo "This card carries $((k / 2)) apps (Apps - install or update)."
}

# Card layout: pcm4-wireless/apps/apps.sha256 ("<sha256>  <id>/app.jar" and
# "<sha256>  <id>/app.properties" per app) and pcm4-wireless/apps/<id>/.
# Optional pcm4-wireless/apps/remove.list: ids to remove.
apps_install() {
    list=$card/apps/apps.sha256
    [ -f "$list" ] || { echo 'This card carries no apps. Nothing changed.'; return 2; }
    ids=$(awk '{ n = split($2, p, "/"); if (n == 2 && p[2] == "app.jar") print p[1] }' "$list")
    count=0 need=0
    for id in $ids; do
        apps_id_ok "$id" || { echo "REFUSED: bad app folder name on the card. Nothing changed."; return 2; }
        for f in app.jar app.properties; do
            want=$(awk -v n="$id/$f" '$2 == n { print $1 }' "$list" | sed -n 1p)
            [ -f "$card/apps/$id/$f" ] && [ "${#want}" = 64 ] && [ "$(apps_digest "$card/apps/$id/$f")" = "$want" ] ||
                { echo "REFUSED: $id/$f does not match the card's apps.sha256. Nothing changed."; return 2; }
        done
        [ "$(apps_size "$card/apps/$id/app.jar")" -le "$max_jar" ] && [ "$(apps_size "$card/apps/$id/app.properties")" -le "$max_props" ] ||
            { echo "REFUSED: $id is too big. Nothing changed."; return 2; }
        need=$((need + $(apps_size "$card/apps/$id/app.jar") / 1024 + 8))
        count=$((count + 1))
    done
    [ "$count" -gt 0 ] && [ "$count" -le "$max_apps" ] || { echo 'REFUSED: no apps or too many on the card. Nothing changed.'; return 2; }
    free=$(apps_free_kb)
    if [ -n "$free" ] && [ "$free" -lt $((need + 2048)) ]; then
        echo "REFUSED: /mnt/persist has $free KB free; the apps need $need KB plus 2048 KB reserve. Nothing changed."
        return 2
    fi
    [ -n "$free" ] || echo 'Free space in /mnt/persist unknown; the apps are small, going on.'
    mkdir -p "$apps" "$st" || { echo 'FAILED: cannot create /mnt/persist/pcm4-apps.'; return 1; }
    for id in $ids; do
        new=$apps/$id.new
        rm -rf "$new" 2>/dev/null
        mkdir "$new" && cat "$card/apps/$id/app.jar" > "$new/app.jar" && cat "$card/apps/$id/app.properties" > "$new/app.properties" ||
            { rm -rf "$new"; echo "FAILED: copying $id. The apps already installed are unchanged."; return 1; }
        for f in app.jar app.properties; do
            want=$(awk -v n="$id/$f" '$2 == n { print $1 }' "$list" | sed -n 1p)
            [ "$(apps_digest "$new/$f")" = "$want" ] || { rm -rf "$new"; echo "FAILED: $id/$f read back wrong. The apps already installed are unchanged."; return 1; }
        done
    done
    # Allow list first without the apps being replaced (an old jar never runs
    # under a new hash), then the folders, then the new list.
    awk -v ids=" $(echo $ids) " 'index(ids, " " $2 " ") == 0' "$apps/allowed.list" > "$apps/allowed.list.new" 2>/dev/null
    mv -f "$apps/allowed.list.new" "$apps/allowed.list" || { echo 'FAILED: allow list.'; return 1; }
    for id in $ids; do
        old=
        [ ! -d "$apps/$id" ] || { rm -rf "$apps/$id.old"; mv "$apps/$id" "$apps/$id.old" && old=1; }
        mv "$apps/$id.new" "$apps/$id" || { echo "FAILED: placing $id."; return 1; }
        rm -rf "$apps/$id.old"
        sum=$(awk -v n="$id/app.jar" '$2 == n { print $1 }' "$list" | sed -n 1p)
        echo "$sum $id" >> "$apps/allowed.list" || { echo 'FAILED: allow list.'; return 1; }
        if [ -n "$old" ]; then echo "updated: $id (settings, data and on/off kept)"
        else echo "installed: $id (off; switch it on in CarPlay settings, Apps)"; fi
    done
    if [ -f "$card/apps/remove.list" ]; then
        for id in $(awk '{ print $1 }' "$card/apps/remove.list"); do
            apps_id_ok "$id" && [ -d "$apps/$id" ] || continue
            awk -v id="$id" '$2 != id' "$apps/allowed.list" > "$apps/allowed.list.new" && mv -f "$apps/allowed.list.new" "$apps/allowed.list"
            rm -rf "$apps/$id" "$data/$id" "$st/$id.conf" "$st/$id.settings" "$st/$id.open" "$st/$id.settled"
            echo "removed: $id"
        done
    fi
    sync
    echo "DONE: $count apps from this card. They show in CarPlay settings, Apps (no restart needed)."
}

apps_remove() {
    rm -rf "$apps" "$data" 2>/dev/null
    rm -f "$last" "$tmp/pcm4ac-apps-off" 2>/dev/null
    [ ! -d "$apps" ] && [ ! -d "$data" ]
}

case "${1-}" in
    keep) apps_keep ;;
    boot) apps_boot ;;
    status) apps_status ;;
    install) apps_install ;;
    off)
        mkdir -p "$apps" && : > "$apps/off" && sync && echo 'DONE: every app is switched off. Open apps close the next time the list is opened; restart PCM to be sure.' ;;
    on)
        rm -f "$apps/off" && sync && echo 'DONE: apps allowed again; each keeps its own on/off.' ;;
    remove)
        apps_remove && sync && echo 'DONE: every app, its settings and its data removed. Restart PCM once.' ||
            { echo 'FAILED: some app files could not be removed.'; exit 1; } ;;
    wipe) apps_remove ;;
    *) echo 'usage: pcm4ac-apps.sh status|install|off|on|remove|wipe|boot|keep'; exit 2 ;;
esac
