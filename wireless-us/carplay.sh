#!/bin/sh
# One-press CarPlay actions of the GEM PCM4_CarPlay screen (v0.6.1):
#   carplay.sh install    install or upgrade wired + wireless CarPlay
#   carplay.sh alt-only   wired CarPlay, Alt Screen and settings page only
#   carplay.sh restore    everything back to stock
#   carplay.sh status     what is installed and the next step
# It only runs the verified installers in order: manage.sh (wireless) and
# pcm4ac-kit/wired/action.sh (wired). Each checks the files it changes
# against their records before it changes anything. Runs on MMX from the card.
set -eu
umask 077
export PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin:${PATH:-}
unset LD_PRELOAD 2>/dev/null || :

action=${1-}
card=${2:-${0%/*}}
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
tests=${card%/*}/pcm4ac-kit
app=$prefix/mnt/app
root=$app/root/pcm4-wireless
state=$prefix/mnt/persist/pcm4-wireless
ram=$prefix/ramdisk/var/run/pcm4-wireless
projection=$app/root/pcm4-projection
records=$prefix/mnt/persist/pcm4-carplay
watcher=$app/root/pcm4-bootcard
record=$records/installed
# 0.7.0: one note at a fixed path that tells anyone looking at the unit what
# this project placed or replaced. Install writes it, Restore stock removes it.
note=$app/root/pcm4ac-INSTALLED.txt
verify=$card/pcm4-verify
. "$card/qnx-tools.sh"
case $action in install|alt-only|restore|status) ;; *) echo 'Unknown CarPlay action.' >&2; exit 2 ;; esac

fail() { echo "CarPlay: $*" >&2; exit 1; }

digest_matches() {
    [ -f "$1" ] && [ ! -L "$1" ] || return 1
    if [ -n "$prefix" ]; then
        actual=$(shasum -a 256 "$1") || return 1
        [ "${actual%% *}" = "$2" ]
    else
        "$verify" "$1" "$2" >/dev/null 2>&1
    fi
}

conf_value() {
    sed -n "s/^$1=\([A-Za-z0-9_.-]*\)\$/\1/p" "$2" 2>/dev/null | sed -n 1p
}

version=$(conf_value version "$card/region.conf")
region=$(conf_value region "$card/region.conf")
[ -n "$version" ] && [ -n "$region" ] || fail 'This card has no region.conf.'

wireless_state() {
    if [ ! -e "$root" ] && [ ! -e "$state" ] && [ ! -e "$root.old" ]; then
        echo none
    elif [ -f "$state/enabled" ]; then
        echo installed
    elif [ -f "$state/trial.pending" ]; then
        echo staged
    elif [ -f "$state/trial.consumed" ]; then
        echo trial
    else
        echo partial
    fi
}

installed_version() {
    found=$(conf_value version "$root/region.conf")
    echo "${found:-an earlier build}"
}

same_wireless() {
    [ -f "$root/payload.sha256" ] && files_match "$card/payload.sha256" "$root/payload.sha256"
}

# The wired install of this card: its receipt, its backup holding this card's
# manifest, and every installed file with the manifest's digest.
wired_current() {
    [ -f "$projection/backup-path" ] && [ -f "$tests/wired/full/manifest" ] || return 1
    backup=$(cat "$projection/backup-path")
    case $backup in "$app"/root/pcm4-backup-*) ;; *) return 1 ;; esac
    files_match "$backup/manifest" "$tests/wired/full/manifest" || return 1
    [ "$(cat "$projection/complete-install" 2>/dev/null)" = wired ] || return 1
    while IFS='|' read -r source target mode expected original; do
        digest_matches "$prefix$target" "$expected" || return 1
    done < "$tests/wired/full/manifest"
}

wired_state() {
    if wired_current; then
        echo current
    elif [ -e "$projection" ] || [ -e "$app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar" ]; then
        echo other
    else
        echo stock
    fi
}

manage() {
    sh "$card/manage.sh" "$1"
}

# 0.8.5-rc2: no in-place upgrade from a build before 0.7.7. Restore stock (it
# still knows every older build's files), restart PCM, then install.
# True when $1 is not a MAJOR.MINOR.PATCH[-rcN] at or after 0.7.7.
before_077() {
    v=${1%%-*}
    case $v in ''|*[!0-9.]*|.*|*.|*..*) return 0 ;; esac
    major=${v%%.*}
    rest=${v#*.}
    [ "$rest" != "$v" ] || return 0
    minor=${rest%%.*}
    patch=${rest#*.}
    [ "$patch" != "$rest" ] || patch=0
    patch=${patch%%.*}
    [ "$major" -eq 0 ] || return 1
    [ "$minor" -le 7 ] || return 1
    [ "$minor" -eq 7 ] || return 0
    [ "$patch" -lt 7 ]
}

# Prints the version of an installed build older than 0.7.7 ("an unknown
# build" when it has none); prints nothing when there is none.
old_install() {
    found=
    case $(wireless_state) in
        installed|staged|trial)
            found=$(conf_value version "$root/region.conf")
            # An upgrade cut between its two renames: manage.sh brings it back.
            [ -n "$found" ] || [ -e "$root" ] || found=$(conf_value version "$root.old/region.conf")
            before_077 "$found" && { echo "${found:-an unknown build}"; return 0; }
            ;;
    esac
    [ "$(wired_state)" = other ] || return 0
    wired_found=$(conf_value version "$record")
    [ -n "$wired_found" ] || wired_found=$found
    before_077 "$wired_found" && echo "${wired_found:-an unknown build}"
    return 0
}

refuse_old() {
    old=$(old_install)
    [ -z "$old" ] && return 0
    case $old in [0-9]*) old=v$old ;; esac
    echo "Installed: CarPlay $old."
    echo 'Upgrading in place from a version before 0.7.7 is not supported.'
    echo 'Nothing was changed. Select Restore stock on this card, restart PCM,'
    echo "then select Install or upgrade to install v$version."
    fail 'Restore stock first (version before 0.7.7).'
}

# 0.6.17: every install or upgrade also leaves a verified copy of the stock
# recovery files on the SD card (pcm4ac-kit/backups/, as the GEM backup item).
# The restore itself uses the copies on the unit; this one is for emergencies,
# so a failure is reported and the install goes on.
sd_backup() {
    echo 'Copying the stock recovery files to the SD card (pcm4ac-kit/backups/).'
    manage backup || echo 'WARNING: the SD card copy failed; the copy on the unit is kept. Continuing.'
}

# The wired installer refuses while wireless files exist unless it runs from
# here with the wireless runtime stopped for this boot.
wired() {
    echo "Wired step: $2"
    PCM4_CARPLAY_ONE_PRESS=1 sh "$tests/wired/action.sh" "$1"
}

write_record() {
    mkdir -p "$records"
    {
        echo '# Written by carplay.sh: the CarPlay package this card installed.'
        echo "version=$version"
        echo "region=$region"
        echo "package=$1"
    } > "$record.new"
    mv -f "$record.new" "$record"
    sync
    write_note "$1"
}

# Paths in the note are the unit's own (no test prefix).
note_path() { echo "${1#"$prefix"}"; }

note_body() {
    echo '# pcm4ac - Porsche PCM4 CarPlay Alt Cluster (wired and wireless CarPlay add-on)'
    echo '# https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster'
    echo '# Written by the install card (carplay.sh); removed by "Restore stock".'
    echo '# Every file or folder below was added or replaced by this project.'
    echo '# Older names start with pcm4-; names from 0.7.0 start with pcm4ac-.'
    echo 'project=pcm4ac'
    echo "version=$version"
    echo "profile=$region"
    echo "package=$1"
    echo '[wired]'
    if [ -f "$tests/wired/full/manifest" ]; then
        awk -F'|' 'NF >= 5 && $2 ~ /^\// { print ($5 == "NEW" ? "added " : "replaced ") $2 }' \
            "$tests/wired/full/manifest"
    fi
    [ ! -d "$watcher" ] || echo "added $(note_path "$watcher")/ (boot-time SD card check: log and restore cards)"
    echo "added $(note_path "$record") (install record)"
    [ -d "$root" ] || return 0
    echo '[wireless]'
    echo "added $(note_path "$root")/ (wireless build; stock btstack and smartphone_integrator kept in wired/)"
    echo "replaced $(note_path "$app")/eso/bin/apps/btstack (boot dispatcher)"
    echo "replaced $(note_path "$app")/eso/bin/apps/smartphone_integrator (boot dispatcher)"
    [ ! -f "$root/wired/uaputl" ] || echo "replaced $(note_path "$app")/armle/sbin/uaputl (hotspot stop/start marker; stock kept in wired/)"
    echo "added $(note_path "$state")/ (settings and pairing)"
    if [ -f "$root/saved-readback.sh" ]; then
        for profile in "$card"/saved-pf/modified/*; do
            [ -f "$profile" ] && echo "replaced /mnt/system/etc/${profile##*/} (firewall profile)"
        done
        echo 'added /mnt/system/etc/pcm4-carplay-pf.conf (CarPlay firewall rules)'
        echo 'added /mnt/persist/pcm4-cn-pf-originals/ (factory firewall profiles, used by Restore)'
    fi
    # Laid by pcm4ac-wifi-ap.sh at each boot; the files on flash stay stock.
    echo '[each boot, RAM only]'
    echo 'linked /eso/telephone/start-ap.sh -> /ramdisk/var/run/pcm4-wireless/wifi-ap/start-ap.sh (hotspot set-up)'
}

# Informational only: a failure is reported and never stops an install.
write_note() {
    if [ -z "$prefix" ] && ! mount -uw /mnt/app; then
        echo "WARNING: could not write $(note_path "$note")."
        return 0
    fi
    if note_body "$1" > "$note.new" 2>/dev/null && mv -f "$note.new" "$note"; then
        sync
    else
        rm -f "$note.new" 2>/dev/null || :
        echo "WARNING: could not write $(note_path "$note")."
    fi
    [ -n "$prefix" ] || mount -ur /mnt/app || :
}

remove_note() {
    [ -e "$note" ] || [ -e "$note.new" ] || return 0
    [ -n "$prefix" ] || mount -uw /mnt/app || return 1
    rm -f "$note" "$note.new"
    sync
    [ -n "$prefix" ] || mount -ur /mnt/app || :
    [ ! -e "$note" ]
}

# v0.6.7: the boot-time SD card check (pcm4-restore.txt / pcm4-log.txt) also
# for wired CarPlay alone (Alt Screen only): pcm4-bootcard.sh and the restore
# files it builds its RAM kit from, each copied from this card and checked
# against its payload.sha256, in /mnt/app/root/pcm4-bootcard. The wired
# lsd.sh starts it once per boot (the RAM gate it shares with the wireless
# boot.sh). Optional: a failure here never changes the wired install.
watcher_rows() {
    awk 'NF == 2 && ($2 == "pcm4-bootcard.sh" || $2 == "qnx-tools.sh" || $2 == "pcm4-verify" ||
        $2 == "region.conf" || $2 == "saved-profiles.sh" || $2 ~ /^(dispatch|restore-kit|saved-pf)\//) { print }' \
        "$card/payload.sha256"
}

watcher_copy() {
    new=$watcher.new
    rm -rf "$new" && mkdir -p "$new" || return 1
    watcher_rows > "$new/payload.sha256" || return 1
    grep -q '  pcm4-bootcard\.sh$' "$new/payload.sha256" || return 1
    while read -r digest rel; do
        case $rel in *..*|/*) return 1 ;; esac
        case $rel in */*) mkdir -p "$new/${rel%/*}" || return 1 ;; esac
        cp "$card/$rel" "$new/$rel" && chmod 700 "$new/$rel" && digest_matches "$new/$rel" "$digest" || return 1
    done < "$new/payload.sha256"
    chmod 600 "$new/payload.sha256"
    rm -rf "$watcher" && mv "$new" "$watcher"
}

watcher_install() {
    if [ -f "$watcher/payload.sha256" ] && watcher_rows > "$prefix/tmp/pcm4-watcher-rows.$$" 2>/dev/null &&
        files_match "$prefix/tmp/pcm4-watcher-rows.$$" "$watcher/payload.sha256"; then
        rm -f "$prefix/tmp/pcm4-watcher-rows.$$"
        return 0
    fi
    rm -f "$prefix/tmp/pcm4-watcher-rows.$$"
    [ -n "$prefix" ] || mount -uw /mnt/app || {
        echo 'Note: the boot-time SD card check was not installed (application volume busy). Wired CarPlay is not affected.'
        return 0
    }
    if watcher_copy; then
        echo "Boot-time SD card check v$version installed (pcm4-log.txt / pcm4-restore.txt)."
    else
        rm -rf "$watcher.new"
        echo 'Note: the boot-time SD card check was not installed. Wired CarPlay is not affected.'
    fi
    sync
    [ -n "$prefix" ] || mount -ur /mnt/app || :
}

watcher_remove() {
    [ -e "$watcher" ] || [ -e "$watcher.new" ] || return 0
    [ -n "$prefix" ] || mount -uw /mnt/app || return 1
    rm -rf "$watcher" "$watcher.new"
    sync
    [ -n "$prefix" ] || mount -ur /mnt/app || :
    [ ! -e "$watcher" ]
}

wired_install() {
    if [ "$(wired_state)" = current ]; then
        echo "Wired CarPlay, Alt Screen and settings page v$version are already installed."
        watcher_install
        return 0
    fi
    wired wired-install 'wired CarPlay, Alt Screen and CarPlay settings page' ||
        fail 'The wired step failed. Its own recovery ran; wired CarPlay works. See the lines above.'
    watcher_install
}

first_step() {
    [ ! -f "$ram/active" ] || fail 'Wireless ran on this boot. Restart PCM, then select Install or upgrade again.'
    sd_backup
    wired_install
    echo 'Wireless step: staging one wireless trial for the next boot.'
    manage test || fail 'The wireless trial could not be staged. See the lines above.'
    write_record trial
    echo "STEP 1 OF 2 DONE (CarPlay v$version)."
    echo 'Restart PCM. Then, with USB unplugged, connect the iPhone wirelessly.'
    echo 'When CarPlay shows over Wi-Fi, select Install or upgrade again to'
    echo 'keep wireless (no further restart).'
}

install() {
    refuse_old
    current=$(wireless_state)
    case $current in
        installed)
            if same_wireless && [ "$(wired_state)" = current ]; then
                write_record full
                echo "CarPlay v$version is already installed. Nothing changed."
                return 0
            fi
            if same_wireless; then
                manage pause || fail 'Nothing was changed. See the lines above.'
                wired_install
            else
                # 0.7.0: wired first, then wireless. A failed wired step leaves the
                # older wired and wireless builds together, as they were; a failed
                # wireless step leaves the new add-on, which also reads the older
                # build's switch files (cn-*). Selecting Install again finishes.
                echo "Upgrading wireless CarPlay from v$(installed_version) to v$version."
                manage upgrade-check || fail 'Nothing was changed. See the lines above.'
                sd_backup
                manage pause || fail 'Nothing was changed. See the lines above.'
                wired_install
                manage upgrade ||
                    fail 'The wireless upgrade stopped. Wired CarPlay works; select Install or upgrade again. See the lines above.'
            fi
            write_record full
            echo "DONE: CarPlay v$version installed. Restart PCM once."
            echo 'Wireless stays enabled and paired.'
            ;;
        trial)
            if same_wireless && [ -f "$ram/active" ]; then
                echo 'Confirming the wireless trial of this boot.'
                manage install ||
                    fail 'Not confirmed yet. Connect the iPhone wirelessly until CarPlay shows, then select Install or upgrade again.'
                write_record full
                echo "DONE: CarPlay v$version is installed. No restart needed."
                return 0
            fi
            [ ! -f "$ram/active" ] ||
                fail 'A wireless trial of another build is running. Restart PCM, then select Install or upgrade again.'
            echo 'The last wireless trial ended without confirmation. Starting over.'
            manage reset
            first_step
            ;;
        staged)
            if same_wireless; then
                wired_install
                write_record trial
                echo 'STEP 1 IS ALREADY DONE. Restart PCM, connect the iPhone wirelessly,'
                echo 'then select Install or upgrade again.'
                return 0
            fi
            echo 'Replacing the staged trial of another build.'
            manage reset
            first_step
            ;;
        partial)
            echo 'Clearing an incomplete wireless installation first.'
            manage reset
            first_step
            ;;
        none) first_step ;;
    esac
}

alt_only() {
    refuse_old
    if [ "$(wireless_state)" != none ]; then
        echo 'Removing wireless CarPlay (Alt Screen only package).'
        manage reset || fail 'Wireless could not be removed. See the lines above.'
    fi
    wired_install
    write_record alt-screen
    echo "DONE: wired CarPlay, Alt Screen and CarPlay settings page v$version. Restart PCM once."
}

restore() {
    echo 'Wireless step: restoring the stock services and firewall.'
    manage reset || fail 'Wireless could not be restored. See the lines above.'
    if [ "$(wired_state)" = stock ]; then
        echo 'The wired files are already stock.'
    else
        wired wired-restore 'restoring the stock wired files' ||
            fail 'The wired restore stopped. See the lines above.'
    fi
    watcher_remove || fail 'The boot-time SD card check could not be removed. See the lines above.'
    remove_note || fail "Could not remove $(note_path "$note")."
    rm -rf "$records"
    sync
    echo 'DONE: CarPlay files are back to stock. Restart PCM once.'
}

status() {
    echo "This card: CarPlay v$version ($region)."
    if [ -f "$record" ]; then
        echo "Last installed from a card: v$(conf_value version "$record"), package $(conf_value package "$record")."
    fi
    case $(wired_state) in
        current) echo "Wired CarPlay, Alt Screen, settings page: v$version." ;;
        other) echo 'Wired CarPlay, Alt Screen, settings page: another version.' ;;
        stock) echo 'Wired CarPlay files: stock.' ;;
    esac
    wireless=$(wireless_state)
    match=
    [ "$wireless" = none ] || { same_wireless && match=", this card's build" || match=", v$(installed_version)"; }
    case $wireless in
        installed) echo "Wireless CarPlay: installed$match." ;;
        staged) echo "Wireless CarPlay: trial staged for the next boot$match." ;;
        trial)
            if [ -f "$ram/active" ]; then
                echo "Wireless CarPlay: trial running on this boot$match."
            else
                echo "Wireless CarPlay: trial ended without confirmation$match."
            fi
            ;;
        partial) echo 'Wireless CarPlay: incomplete; Install or upgrade clears it.' ;;
        none) echo 'Wireless CarPlay: not installed.' ;;
    esac
    if [ -n "$(old_install)" ]; then
        echo 'Next: Restore stock, restart PCM, then Install or upgrade (no in-place upgrade from before 0.7.7).'
        return 0
    fi
    case $wireless in
        staged) echo 'Next: restart PCM, connect the iPhone wirelessly, select Install or upgrade.' ;;
        trial) echo 'Next: with CarPlay shown over Wi-Fi, select Install or upgrade.' ;;
        installed) same_wireless && [ "$(wired_state)" = current ] ||
            echo 'Next: Install or upgrade brings everything to this card in one step.' ;;
        *) echo 'Next: Install or upgrade (two steps: one restart in between).' ;;
    esac
}

case $action in
    install) install ;;
    alt-only) alt_only ;;
    restore) restore ;;
    status) status ;;
esac
