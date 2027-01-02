#!/bin/sh
# Test, promote and restore the exact pre-trial wired binaries.
set -eu
umask 077
export PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:${PATH:-}
unset LD_PRELOAD 2>/dev/null || :

action=${1:-}
card=${2:-${0%/*}}
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
app=$prefix/mnt/app
apps=$app/eso/bin/apps
root=$app/root/pcm4-wireless
state=$prefix/mnt/persist/pcm4-wireless
run=$prefix/ramdisk/var/run
ram=$run/pcm4-wireless
lock=$run/.pcm4-wireless-install
verify=$card/pcm4-verify
. "$card/qnx-tools.sh"
services='btstack smartphone_integrator'
# 0.8.0: the stock uaputl is replaced by a patched copy that writes
# started/stopped to $ram/hotspot after each successful bss_start/bss_stop
# (gpl-source/patchers/uaputl_hotspot_patcher.py). Pairs stock:patched sha256;
# the payload holds the patched copy as uaputl/<first 8 of stock>/uaputl and
# the stock file is kept as $root/wired/uaputl. Optional: a unit with another
# build keeps its stock file and the daemon just gets no marker.
uaputl=$app/armle/sbin/uaputl
uaputl_builds='5eac78c3e12b87acc5e34f76d45a25b36291af1b8a04bcc1bd97a632ff20519d:a0ef56c8b705cf558c478ededa39c207faa75a33cd723268baa773c513622fc6 e0bf19668b3a300d2591462c94415fce9f7b82684d5fc8509d1ae4e380634d0e:fbb86c139675f8eb3745caeb67afb724bd641a4604a23ad010c4466b285b5bd2'
# 0.8.5-rc6: on MU0815/MU0816/MU0818 the stock connectionmanager starts the
# hotspot 40 MHz wide (HTCapInfo 0x116e, channel with a secondary channel);
# the patched copy writes the later builds' 20 MHz settings
# (gpl-source/patchers/connman_20mhz_patcher.py). Same pairs and layout as
# uaputl: connectionmanager/<first 8 of stock>/connectionmanager, stock in
# $root/wired/connectionmanager. Every other build is already 20 MHz and is
# left alone.
connman=$apps/connectionmanager
connman_builds='040b5370478a5b41fe7ecffc45788e4f36b530f1293824e9e3f537e5d7516c65:02ff5648fc93c0ce0e9637fc8c90c4deac70a6bc0f4cc4f75f7951a3bd55e856 5995c1bb4e25510a3b7b5c555dad6fe0fdcc8cef9d14abe0565039583a3b89cd:ffe4f8a84d2bb382dfb71515fd0f7d6a88e2dbf0bfdee7ce60aa5d4a04342f17 1a0d8fcfe43a06d874ef4dbe9761786441d54534d87cd658f862026b128c79ff:ac18c2df37813243d9384d24f873c19c8b077ce97ecfa2a94771102b19870e62'
app_writable=0
draft=
scratch=

fail() { echo "PCM4 Wireless CarPlay. $*" >&2; exit 1; }
cleanup() {
    result=$?
    trap - 0
    [ -z "$draft" ] || rm -rf "$draft" || result=1
    [ -z "$scratch" ] || rm -rf "$scratch" || result=1
    if [ "$app_writable" = 1 ] && [ -z "$prefix" ]; then
        sync
        mount -ur /mnt/app || result=1
    fi
    rm -rf "$lock" || result=1
    exit "$result"
}
case $action in backup|test|install|reset|firewall-restore|upgrade|upgrade-check|pause) ;; *) fail 'Unknown wireless action.' ;; esac
[ -d "$run" ] && mkdir "$lock" || fail 'Another wireless action is running.'
trap cleanup 0
trap 'exit 1' 1 2 15

digest_matches() {
    [ -f "$1" ] && [ ! -L "$1" ] || return 1
    if [ -n "$prefix" ]; then
        actual=$(shasum -a 256 "$1") || return 1
        [ "${actual%% *}" = "$2" ]
    else
        "$verify" "$1" "$2"
    fi
}

verify_tree() {
    manifest=${2:-$card/payload.sha256}
    [ -f "$manifest" ] && [ -s "$manifest" ] || return 1
    while read -r digest rel extra; do
        [ -z "$extra" ] && [ "${#digest}" -eq 64 ] || return 1
        case $rel in ''|/*|*..*|*[!a-zA-Z0-9_./-]*) return 1 ;; esac
        digest_matches "$1/$rel" "$digest" || return 1
    done < "$manifest"
}

verify_factory() {
    [ -f "$card/factory.sha256" ] && [ -s "$card/factory.sha256" ] || return 1
    while read -r digest rel alternate extra; do
        [ -z "$extra" ] && [ "${#digest}" -eq 64 ] || return 1
        target=$app/$rel
        case $rel in
            eso/bin/apps/btstack|eso/bin/apps/smartphone_integrator)
                if [ -d "$root/wired" ]; then
                    target=$root/wired/${rel##*/}
                fi
                # 0.7.4: a profile may list one known non-stock SI (a binary
                # FEC patch) as the alternate; si_patch_note warns about it.
                if [ -n "$alternate" ] && [ "$rel" = eso/bin/apps/smartphone_integrator ]; then
                    [ "${#alternate}" -eq 64 ] || return 1
                    digest_matches "$target" "$digest" >/dev/null 2>&1 ||
                        digest_matches "$target" "$alternate" || return 1
                    continue
                fi
                ;;
            eso/bin/apps/dio_manager)
                if [ -n "$alternate" ]; then
                    [ "${#alternate}" -eq 64 ] || return 1
                    digest_matches "$target" "$digest" >/dev/null 2>&1 ||
                        digest_matches "$target" "$alternate" || return 1
                    continue
                fi
                ;;
            eso/lib/libairplay.so) ;;
            *) return 1 ;;
        esac
        [ -z "$alternate" ] && digest_matches "$target" "$digest" || return 1
    done < "$card/factory.sha256"
}

write_service() {
    source=$1
    destination=$2
    temporary=$destination.pcm4-wireless-new
    [ ! -e "$temporary" ] && [ ! -L "$temporary" ] || return 1
    if cp -p "$source" "$temporary" && files_match "$source" "$temporary" &&
        mv -f "$temporary" "$destination"; then
        files_match "$source" "$destination"
    else
        rm -f "$temporary"
        return 1
    fi
}

# Prints "stock|patched SHORT STOCK PATCHED" when file $2 is a known build
# of the stock:patched pairs in $1.
patched_kind() {
    for pair in $1; do
        stock=${pair%%:*}
        patched=${pair#*:}
        short=${stock%"${stock#????????}"}
        if digest_matches "$2" "$stock" >/dev/null 2>&1; then
            echo "stock $short $stock $patched"
            return 0
        fi
        if digest_matches "$2" "$patched" >/dev/null 2>&1; then
            echo "patched $short $stock $patched"
            return 0
        fi
    done
    return 1
}
uaputl_kind() { patched_kind "$uaputl_builds" "$1"; }
connman_kind() { patched_kind "$connman_builds" "$1"; }

# With the wireless dispatchers: keep the stock file in wired/, then write the
# patched copy. Never fatal: on any failure the stock file stays (or goes back).
# $1 name (payload folder and wired/ file), $2 installed file, $3 build pairs,
# $4 what the patch gives, $5 message for a build not in $3.
patched_apply() {
    pk_name=$1
    pk_target=$2
    pk_what=$4
    pk_other=$5
    [ -f "$pk_target" ] || { echo "$pk_name: not found; stock kept (no $pk_what)."; return 0; }
    kind=$(patched_kind "$3" "$pk_target") || {
        echo "$pk_name: $pk_other"
        return 0
    }
    set -- $kind
    backup=$root/wired/$pk_name
    if [ "$1" = patched ]; then
        digest_matches "$backup" "$3" >/dev/null 2>&1 && { echo "$pk_name: $pk_what build already in place."; return 0; }
        echo "$pk_name: patched file without its stock copy; left as is."
        return 0
    fi
    copy=$root/$pk_name/$2/$pk_name
    digest_matches "$copy" "$4" || { echo "$pk_name: the patched copy is missing from this build; stock kept."; return 0; }
    if ! digest_matches "$backup" "$3" >/dev/null 2>&1; then
        rm -f "$backup.new"
        cp -p "$pk_target" "$backup.new" && digest_matches "$backup.new" "$3" && mv -f "$backup.new" "$backup" || {
            rm -f "$backup.new"
            echo "$pk_name: could not keep the stock copy; stock kept."
            return 0
        }
    fi
    patched_swap_clear "$pk_target" || { echo "$pk_name: an interrupted swap is in the way; stock kept."; return 0; }
    if write_service "$copy" "$pk_target" && digest_matches "$pk_target" "$4"; then
        echo "$pk_name: $pk_what build installed (stock $2 kept in wired/)."
    else
        write_service "$backup" "$pk_target" || :
        echo "$pk_name: could not install the $pk_what build; stock kept."
    fi
    return 0
}

uaputl_apply() {
    if [ -f "$state/uaputl-marker.disabled" ]; then
        echo 'uaputl: uaputl-marker.disabled, stock file kept.'
        return 0
    fi
    patched_apply uaputl "$uaputl" "$uaputl_builds" 'hotspot marker' \
        'not a known stock build; stock kept (no hotspot marker).'
}

# 0.8.5-rc6: $state/connman-20mhz.disabled keeps the stock (40 MHz) file.
connman_apply() {
    if [ -f "$state/connman-20mhz.disabled" ]; then
        echo 'connectionmanager: connman-20mhz.disabled, stock file kept.'
        return 0
    fi
    patched_apply connectionmanager "$connman" "$connman_builds" '20 MHz hotspot' \
        'stock kept (not one of the 40 MHz hotspot builds).'
}

# Before the stock services go back (reset, upgrade): the stock file too.
# $1 name, $2 installed file, $3 build pairs.
patched_restore() {
    pk_name=$1
    pk_target=$2
    backup=$root/wired/$pk_name
    [ -f "$backup" ] || return 0
    kind=$(patched_kind "$3" "$pk_target") || {
        echo "$pk_name: changed outside this installer; left as is."
        return 0
    }
    set -- $kind
    [ "$1" = patched ] || return 0
    digest_matches "$backup" "$3" || return 1
    patched_swap_clear "$pk_target" || return 1
    write_service "$backup" "$pk_target" && digest_matches "$pk_target" "$3" || return 1
    echo "$pk_name: stock file restored."
}
uaputl_restore() { patched_restore uaputl "$uaputl" "$uaputl_builds"; }
connman_restore() { patched_restore connectionmanager "$connman" "$connman_builds"; }

patched_swap_clear() {
    swap=$1.pcm4-wireless-new
    [ ! -L "$swap" ] || return 1
    [ ! -e "$swap" ] || { [ -f "$swap" ] && rm -f "$swap"; }
}

verify_services() {
    for service in $services; do
        [ -f "$apps/$service" ] && [ ! -L "$apps/$service" ] || return 1
        files_match "$apps/$service" "$root/dispatch/$service" && continue
        [ "$1" = mixed ] && files_match "$apps/$service" "$root/wired/$service" || return 1
    done
}

verify_saved_services() {
    [ -d "$root/wired" ] && [ ! -L "$root/wired" ] || return 1
    for service in $services; do
        digests=$(awk -v path="eso/bin/apps/$service" '
            $2 == path && length($1) == 64 && (NF == 2 ||
                (NF == 3 && length($3) == 64 && path ~ /smartphone_integrator$/)) { print $1, $3; n++ }
            END { if (n != 1) exit 1 }
        ' "$card/factory.sha256") || return 1
        digest=${digests%% *}
        alternate=${digests#* }
        digest_matches "$root/wired/$service" "$digest" >/dev/null 2>&1 && continue
        [ -n "$alternate" ] && digest_matches "$root/wired/$service" "$alternate" || return 1
    done
}

# 0.7.4 (0.8.0: also MU0818, MU1101, MU1022, MU1302): the factory SI is the profile's
# known FEC-patched variant (factory.sha256 alternate column). Wireless runs
# our SI built from the stock file, without that patch; the user's own SI stays
# the wired copy. Warning only.
si_patch_note() {
    alternate=$(awk '$2 == "eso/bin/apps/smartphone_integrator" && NF == 3 { print $3 }' "$card/factory.sha256" 2>/dev/null) || alternate=
    [ "${#alternate}" -eq 64 ] || return 0
    target=$apps/smartphone_integrator
    [ ! -d "$root/wired" ] || target=$root/wired/smartphone_integrator
    digest_matches "$target" "$alternate" >/dev/null 2>&1 || return 0
    echo 'WARNING: this smartphone_integrator is not the stock file. It carries a'
    echo 'third-party patch that forces every feature code (FEC) on; CarPlay on'
    echo 'this car was probably enabled that way. Wireless CarPlay runs our own'
    echo 'copy built from the stock file, without that patch: enable CarPlay again'
    echo 'with M.I.B. (GEM > m.i.b. > add FECs / CP/AA coding, FEC 00060800)'
    echo 'before using wireless CarPlay, or it may be refused. Wired CarPlay keeps'
    echo 'your file, and Restore stock puts it back.'
    echo 'Guide: https://stormeye818.github.io/porsche-carplay-tool/'
}

writable_app() {
    [ -n "$prefix" ] || mount -uw /mnt/app || return 1
    app_writable=1
}

remove_interrupted_swap() {
    swap=$apps/$1.pcm4-wireless-new
    [ ! -L "$swap" ] || return 1
    [ ! -e "$swap" ] || { [ -f "$swap" ] && rm -f "$swap"; }
}

saved_profiles() {
    verify_tree "$card" "$card/saved-pf.sha256" || return 1
    sh "$card/saved-profiles.sh" "$1" "$card"
}

cancel_saved_install() {
    saved_profiles restore || fail 'Saved firewall recovery failed. Use Reset from this card before retrying.'
    fail "$1 Factory firewall profiles restored."
}

if [ "$action" = firewall-restore ]; then
    [ -f "$card/saved-profiles.sh" ] || fail 'Use the saved-firewall card for this action.'
    saved_profiles restore || fail 'Could not restore the factory firewall.'
    exit 0
fi

if [ ! -f "$card/saved-profiles.sh" ] && [ "$action" != backup ] &&
    { [ -f "$root/saved-readback.sh" ] ||
      [ -f "$prefix/mnt/system/etc/pcm4-carplay-pf.conf" ]; }; then
    fail 'Use the matching saved-firewall card to Reset the saved configuration first.'
fi

if [ "$action" = backup ]; then
    verify_tree "$card" && verify_factory || fail 'The SD payload or target firmware identity differs.'
    sd=$card/..
    wired=$sd/pcm4ac-kit/wired/full/install.sh
    [ -f "$wired" ] || fail 'The wired recovery tools are missing from this card.'
    if [ -n "$prefix" ]; then
        export PCM4_INSTALL_TEST=1 PCM4_INSTALL_ROOT="$prefix"
    fi
    backups=$sd/pcm4ac-kit/backups
    mkdir -p "$backups" || fail 'Cannot write to SD1.'
    name=carplay-$(card_stamp)-$$
    mkdir "$backups/.$name" || fail 'Cannot create the recovery directory.'
    draft=$backups/.$name
    receipt=$app/root/pcm4-projection/backup-path
    if [ -f "$receipt" ]; then
        original=$(cat "$receipt")
        case $original in
            "$app"/root/pcm4-backup-*) ;;
            *) fail 'The installed wired recovery receipt has an unexpected path.' ;;
        esac
        sh "$wired" --export-backup "$original" "$draft/wired" || fail 'Wired recovery export failed.'
    else
        sh "$wired" --backup "$draft/wired" || fail 'Wired recovery backup failed.'
    fi
    mkdir "$draft/wireless"
    cp "$card/factory.sha256" "$draft/wireless/factory.sha256"
    while read -r digest rel alternate; do
        case $rel in eso/bin/apps/btstack|eso/bin/apps/smartphone_integrator) ;; *) continue ;; esac
        service=${rel##*/}
        original=$apps/$service
        [ ! -d "$root/wired" ] || original=$root/wired/$service
        cp -p "$original" "$draft/wireless/$service" || fail "Backup verification failed for $service."
        digest_matches "$draft/wireless/$service" "$digest" >/dev/null 2>&1 ||
            { [ -n "$alternate" ] && digest_matches "$draft/wireless/$service" "$alternate"; } ||
            fail "Backup verification failed for $service."
    done < "$card/factory.sha256"
    # 0.8.0: the stock uaputl as well (the installed one may be the patched build).
    original=$uaputl
    [ ! -f "$root/wired/uaputl" ] || original=$root/wired/uaputl
    if kind=$(uaputl_kind "$original") && [ "${kind%% *}" = stock ]; then
        cp -p "$original" "$draft/wireless/uaputl" && digest_matches "$draft/wireless/uaputl" "$(echo "$kind" | awk '{ print $3 }')" ||
            fail 'Backup verification failed for uaputl.'
    fi
    # 0.8.5-rc6: and the stock connectionmanager on the 40 MHz builds.
    original=$connman
    [ ! -f "$root/wired/connectionmanager" ] || original=$root/wired/connectionmanager
    if kind=$(connman_kind "$original") && [ "${kind%% *}" = stock ]; then
        cp -p "$original" "$draft/wireless/connectionmanager" &&
            digest_matches "$draft/wireless/connectionmanager" "$(echo "$kind" | awk '{ print $3 }')" ||
            fail 'Backup verification failed for connectionmanager.'
    fi
    sync
    [ ! -e "$backups/$name" ] || fail 'That backup directory already exists.'
    mv "$draft" "$backups/$name"
    draft=
    sync
    echo "Verified CarPlay recovery backup. pcm4ac-kit/backups/$name"
    exit 0
fi

# An upgrade interrupted between its two renames left the installed build in
# $root.old while the services were stock: put it back before anything else.
if [ "$action" != backup ] && [ ! -e "$root" ] && [ ! -L "$root" ] &&
    [ -d "$root.old" ] && [ ! -L "$root.old" ] && [ -f "$root.old/payload.sha256" ]; then
    writable_app || fail 'Could not remount the application volume.'
    mv "$root.old" "$root" || fail 'Could not recover the interrupted upgrade.'
    sync
    echo 'Recovered the wireless build of an interrupted upgrade.'
fi

# Reset and upgrade: no wireless boot after this one, and the running runtime
# stops (runtime.sh watches resetting) before any installed file changes.
stop_wireless() {
    mkdir -p "$state"
    : > "$state/resetting"
    sync
    elapsed=0
    while [ -f "$ram/runtime.pid" ] && [ "$elapsed" -lt 12 ]; do
        sleep 1
        elapsed=$((elapsed + 1))
    done
    [ ! -f "$ram/runtime.pid" ] || fail "The wireless runtime is stopping. Restart PCM and select $1 again."
    firewall=$(installed_file firewall.sh)
    if [ -f "$firewall" ] && [ -f "$ram/filter.wired" ]; then
        sh "$firewall" close || fail "Restart PCM to reload the stock firewall, then select $1 again."
    fi
}

# The r5 mm-ipod launcher link of this boot must not outlive its launcher (a
# plug-in before the restart would find nothing to run).
drop_mm_ipod_link() {
    mm_ipod=$app/armle/usr/sbin/mm-ipod
    if [ -x "$root/pcm4-mm-ipod" ] && "$root/pcm4-mm-ipod" --pcm4-same "$mm_ipod" "$root/pcm4-mm-ipod" 2>/dev/null; then
        rm -f "$mm_ipod" 2>/dev/null || :
        if "$root/pcm4-mm-ipod" --pcm4-same "$mm_ipod" "$root/pcm4-mm-ipod" 2>/dev/null; then
            fail "Could not remove the wired turn-by-turn mm-ipod link. Restart PCM and select $1 again."
        fi
    fi
}

# Pause (carplay.sh): stop the installed wireless runtime for the rest of this
# boot so the wired step may run; the next boot is wireless again.
if [ "$action" = pause ]; then
    [ -d "$root" ] && [ ! -L "$root" ] && [ -f "$state/enabled" ] || fail 'Wireless CarPlay is not installed.'
    stop_wireless 'Install or upgrade'
    rm -f "$state/resetting"
    sync
    echo 'Wireless stopped for the rest of this boot.'
    exit 0
fi

if [ "$action" = reset ]; then
    [ ! -L "$root" ] && [ ! -L "$state" ] || fail 'Unexpected wireless storage path.'
    if [ ! -d "$root" ]; then
        if [ -f "$card/saved-profiles.sh" ]; then
            saved_profiles restore || fail 'Could not restore the factory firewall.'
        fi
        echo 'The wired boot path is already restored.'
        exit 0
    fi
    verify_saved_services && verify_services mixed || fail 'The recovery snapshot or installed files differ.'
    for service in $services; do
        files_match "$card/dispatch/$service" "$root/dispatch/$service" && continue
        # An older build (v0.6.1 one-press restore): its own record must hold.
        [ -f "$root/payload.sha256" ] && verify_tree "$root" "$root/payload.sha256" ||
            fail 'The installed service dispatcher differs.'
    done
    writable_app || fail 'Could not remount the application volume.'
    mkdir -p "$state"
    rm -f "$state/enabled" "$state/trial.pending"
    stop_wireless Reset
    uaputl_restore || fail 'Could not restore uaputl. The stock copy remains in the wireless folder.'
    connman_restore || fail 'Could not restore connectionmanager. The stock copy remains in the wireless folder.'
    for service in $services; do
        remove_interrupted_swap "$service" || fail "Could not clear the interrupted swap for $service."
        write_service "$root/wired/$service" "$apps/$service" || fail "Could not restore $service. The wired copy remains available."
    done
    if [ -f "$root/saved-readback.sh" ]; then
        saved_profiles restore || fail 'Could not restore the factory firewall.'
    fi
    sync
    drop_mm_ipod_link Reset
    rm -rf "$root" "$state" "$root.new" "$root.old"
    echo 'Wired boot files restored and verified. Restart PCM to finish the reset.'
    exit 0
fi

echo 'Checking SD payload and firmware identity.'
verify_tree "$card" && verify_factory || fail 'The SD payload or target firmware identity differs.'
si_patch_note
[ ! -L "$root" ] && [ ! -L "$state" ] || fail 'Unexpected wireless storage path.'

# Upgrade (carplay.sh, v0.6.1): replace an installed wireless build with this
# card's in one boot. Every installed file is checked against the installed
# build's own record first; then wireless stops, the stock services go back,
# the build is swapped, the new dispatchers go in. Pairing and the enabled
# state stay. Until the last step the services are stock: wired CarPlay.
saved_firewall_upgrade() {
    verify_tree "$card" "$card/saved-pf.sha256" || return 1
    sh "$card/saved-profiles.sh" "$1" "$card" "$2"
}
if [ "$action" = upgrade ] || [ "$action" = upgrade-check ]; then
    [ -d "$root" ] && [ -f "$state/enabled" ] || fail 'Wireless CarPlay is not installed; there is nothing to upgrade.'
    [ ! -L "$root.new" ] && [ ! -L "$root.old" ] || fail 'Unexpected staging directory.'
    echo 'Checking the installed wireless build against its own record.'
    [ -f "$root/payload.sha256" ] && verify_tree "$root" "$root/payload.sha256" ||
        fail 'The installed wireless files differ from their record. Use Restore stock.'
    verify_saved_services && verify_services mixed ||
        fail 'The saved stock services or the installed services differ. Use Restore stock.'
    if files_match "$card/payload.sha256" "$root/payload.sha256"; then
        echo 'This wireless build is already installed.'
        exit 0
    fi
    if [ -f "$root/saved-readback.sh" ]; then
        rules=$(installed_file firewall.rules)
        [ -f "$card/saved-profiles.sh" ] && [ -f "$rules" ] ||
            fail 'The saved firewall cannot be carried to this build. Use Restore stock.'
        saved_firewall_upgrade upgrade-check "$rules" ||
            fail 'The saved firewall differs from the installed build. Use Restore stock.'
    fi
    if [ "$action" = upgrade-check ]; then
        echo 'The installed wireless build can be upgraded.'
        exit 0
    fi
    writable_app || fail 'Could not remount the application volume.'
    echo 'Staging the new wireless build next to the installed one.'
    if [ -d "$root.new" ]; then rm -rf "$root.new"; fi
    mkdir "$root.new" || fail 'Could not create the staging directory.'
    scratch=$root.new
    mkdir "$scratch/wired"
    for service in $services; do
        cp -p "$root/wired/$service" "$scratch/wired/$service" &&
            files_match "$root/wired/$service" "$scratch/wired/$service" || fail "Could not copy the stock $service."
    done
    if [ -f "$root/wired/uaputl" ]; then
        cp -p "$root/wired/uaputl" "$scratch/wired/uaputl" &&
            files_match "$root/wired/uaputl" "$scratch/wired/uaputl" || fail 'Could not copy the stock uaputl.'
    fi
    if [ -f "$root/wired/connectionmanager" ]; then
        cp -p "$root/wired/connectionmanager" "$scratch/wired/connectionmanager" &&
            files_match "$root/wired/connectionmanager" "$scratch/wired/connectionmanager" ||
            fail 'Could not copy the stock connectionmanager.'
    fi
    while read -r digest rel extra; do
        case $rel in */*) mkdir -p "$scratch/${rel%/*}" ;; esac
        cp "$card/$rel" "$scratch/$rel"
        case $rel in *.awk|*.profile|*.rules) chmod 644 "$scratch/$rel" ;; *) chmod 755 "$scratch/$rel" ;; esac
    done < "$card/payload.sha256"
    cp "$card/payload.sha256" "$scratch/payload.sha256"
    verify_tree "$scratch" || fail 'Staged copies failed verification. Nothing was changed.'
    echo 'Stopping wireless for the rest of this boot.'
    stop_wireless 'Install or upgrade'
    echo 'Putting the stock services back.'
    uaputl_restore || fail 'Could not restore uaputl. Wired CarPlay works; select Install or upgrade again.'
    connman_restore || fail 'Could not restore connectionmanager. Wired CarPlay works; select Install or upgrade again.'
    for service in $services; do
        remove_interrupted_swap "$service" || fail "Could not clear the interrupted swap for $service."
        write_service "$root/wired/$service" "$apps/$service" || fail "Could not restore $service. The wired copy remains available."
    done
    sync
    drop_mm_ipod_link 'Install or upgrade'
    if [ -f "$root/saved-readback.sh" ]; then
        saved_firewall_upgrade upgrade "$rules" ||
            fail 'Could not update the saved firewall. Wired CarPlay works; select Install or upgrade again, or Restore stock.'
    fi
    echo 'Replacing the wireless build.'
    if [ -d "$root.old" ]; then rm -rf "$root.old"; fi
    mv "$root" "$root.old" || fail 'Could not move the installed build aside.'
    if ! mv "$scratch" "$root"; then
        mv "$root.old" "$root"
        fail 'Could not move the new build in place. Wired CarPlay works; select Install or upgrade again.'
    fi
    scratch=
    chmod 755 "$root"
    sync
    rm -rf "$root.old"
    echo 'Installing the new boot dispatchers.'
    for service in $services; do
        remove_interrupted_swap "$service" || fail "Could not clear the interrupted swap for $service."
        write_service "$root/dispatch/$service" "$apps/$service" || fail "Could not install the $service dispatcher. Wired CarPlay works; select Install or upgrade again."
    done
    uaputl_apply
    connman_apply
    sync
    rm -f "$state/trial.pending" "$state/resetting"
    sync
    echo 'Wireless CarPlay upgraded; it stays enabled and paired. Restart PCM.'
    exit 0
fi

if [ -d "$root" ]; then
    verify_tree "$root" && files_match "$card/payload.sha256" "$root/payload.sha256" || fail 'A different candidate is staged.'
    verify_services mixed || fail 'A service changed outside this installer.'
fi

session_receipt() {
    kill -0 "$pid" 2>/dev/null || return 1
    if [ ! -f "$card/pcm4ac-media-receipt" ]; then
        [ "$(cat "$ram/session.verified" 2>/dev/null)" = 1 ] || return 1
        echo 1
        return
    fi
    [ -f "$ram/session.media" ] && [ ! -L "$ram/session.media" ] || return 1
    IFS=' ' read -r run_pid daemon_pid epoch generation session receiver_pid extra < "$ram/session.media" || return 1
    [ "$run_pid" = "$pid" ] && [ -z "$extra" ] || return 1
    for number in "$daemon_pid" "$epoch" "$generation" "$session" "$receiver_pid"; do
        case "$number" in ''|0|*[!0-9]*) return 1 ;; esac
    done
    [ "$daemon_pid" != 1 ] && [ "$receiver_pid" != 1 ] &&
        kill -0 "$daemon_pid" 2>/dev/null && kill -0 "$receiver_pid" 2>/dev/null || return 1
    echo "$run_pid $daemon_pid $epoch $generation $session $receiver_pid"
}

if [ "$action" = install ]; then
    [ ! -f "$card/cn-firewall-saved.sh" ] || [ ! -f "$state/enabled" ] ||
        fail 'Wireless CarPlay is already installed.'
    echo 'Checking the wireless trial and live session for this boot.'
    verify_services dispatch || fail 'Run the wireless trial first.'
    # 0.7.6: each condition names itself in the refusal.
    [ -f "$state/trial.consumed" ] || fail 'Complete the trial before installing (no wireless trial boot recorded).'
    [ -f "$ram/active" ] || fail 'Complete the trial before installing (wireless is not running on this boot).'
    [ ! -f "$state/resetting" ] || fail 'Complete the trial before installing (a reset is in progress; restart PCM).'
    [ -S "$prefix/tmp/carplay_si_control.sock" ] ||
        fail 'Complete the trial before installing (the CarPlay service is not ready yet).'
    if [ -f "$card/pcm4ac-firewall.sh" ]; then
        pid=$(cat "$ram/runtime.pid" 2>/dev/null) || fail 'Wireless is no longer running.'
        case $pid in ''|0|1|*[!0-9]*) fail 'Wireless is no longer running.' ;; esac
        receipt=$(session_receipt) ||
            fail 'Connect wireless CarPlay and complete a session before installing.'
        # 0.7.6: the live firewall readback is informational. A verified media
        # session already went through the firewall; the saved profile files
        # were hash-checked when the trial was staged. Some units never write
        # the network marker the readback waits for (MU0816: /tmp/dhcp.opts).
        if [ -s "$ram/filter.applied" ]; then
            echo 'Firewall: live CarPlay rules read back on this boot.'
        else
            echo 'Firewall: live readback not available on this boot; the verified session ran through it.'
        fi
    fi
    if [ -f "$card/cn-firewall-saved.sh" ]; then
        saved_profiles check-stock || fail 'Saved firewall is not stock. Reset before trying again.'
        echo 'Saving verified firewall profiles for the next boot.'
        saved_profiles apply || cancel_saved_install 'Could not save the firewall profiles.'
        [ -s "$ram/filter.applied" ] && [ "$(session_receipt)" = "$receipt" ] ||
            cancel_saved_install 'The verified wireless session ended while saving the firewall.'
    fi
    echo 'Saving wireless boot preference.'
    if ! { : > "$state/enabled.new" && mv -f "$state/enabled.new" "$state/enabled"; }; then
        if [ -f "$card/cn-firewall-saved.sh" ]; then
            cancel_saved_install 'Could not save the wireless boot preference.'
        fi
        fail 'Could not save the wireless boot preference.'
    fi
    sync
    if [ -f "$card/cn-firewall-saved.sh" ]; then
        echo 'Wireless CarPlay enabled. Restart PCM to load the saved firewall.'
    else
        echo 'Wireless CarPlay enabled for future boots.'
    fi
    exit 0
fi

[ ! -f "$state/enabled" ] && [ ! -f "$state/resetting" ] || fail 'Reset the current wireless installation before staging another trial.'
[ ! -f "$ram/active" ] || fail 'The trial is already running on this boot.'
if [ -f "$card/cn-firewall-saved.sh" ]; then
    saved_profiles check-stock || fail 'Factory firewall profiles could not be verified for the trial.'
elif [ -f "$card/saved-profiles.sh" ]; then
    saved_profiles check || fail 'Saved firewall profiles could not be verified.'
fi
writable_app || fail 'Could not remount the application volume.'
if [ ! -d "$root" ]; then
    echo 'Backing up wired services and staging wireless payload.'
    [ ! -L "$root.new" ] || fail 'Unexpected candidate staging directory.'
    if [ -d "$root.new" ]; then rm -rf "$root.new"; fi
    mkdir "$root.new" || fail 'Could not create the candidate staging directory.'
    scratch=$root.new
    mkdir "$scratch/wired"
    for service in $services; do
        cp -p "$apps/$service" "$scratch/wired/$service"
        files_match "$apps/$service" "$scratch/wired/$service"
    done
    while read -r digest rel extra; do
        case $rel in */*) mkdir -p "$scratch/${rel%/*}" ;; esac
        cp "$card/$rel" "$scratch/$rel"
        case $rel in *.awk|*.profile|*.rules) chmod 644 "$scratch/$rel" ;; *) chmod 755 "$scratch/$rel" ;; esac
    done < "$card/payload.sha256"
    cp "$card/payload.sha256" "$scratch/payload.sha256"
    verify_tree "$scratch" || fail 'Staged copies failed verification.'
    mv "$scratch" "$root"
    scratch=
fi
# umask 077 made the payload directory root-only. The HMI JVM checks the
# pcm4ac-hmi-callback flag here, so keep the directory searchable. Pairing and
# trial state stay private under $state.
chmod 755 "$root" || fail 'Could not set the payload directory mode.'

mkdir -p "$state/pairing"
chmod 700 "$state" "$state/pairing"
echo 'Installing verified wireless boot dispatchers.'
for service in $services; do
    remove_interrupted_swap "$service" || fail "Could not clear the interrupted swap for $service."
    write_service "$root/dispatch/$service" "$apps/$service" || fail "Could not stage $service. The wired copy remains available."
done
uaputl_apply
connman_apply
sync
if [ -f "$card/saved-profiles.sh" ] && [ ! -f "$card/cn-firewall-saved.sh" ]; then
    saved_profiles apply || fail 'Could not stage the saved firewall. Reset can restore the factory profiles.'
fi
# 0.6.17: record the firmware identity now, so the first wireless boot skips
# the 9-11 s hash (boot.sh reads $state/identity.sizes, the same record it
# saves after a full check that held). The universal card checked every file
# on this boot (select.sh, record in /tmp); a region card checks them here.
# The record holds the installed manifest and every file size; boot.sh still
# hashes everything when anything differs. A failed check records nothing.
# The check's scratch files are in RAM (gone at restart if Install is cut
# off); its per-file result is also copied to the card as
# pcm4ac-kit/logs/identity-install.txt (paths and digests only).
record_identity() {
    [ -f "$root/identity.manifest" ] && [ -f "$root/identity-check.sh" ] || return 0
    ident_prefix=$prefix
    ident_cache=$run/.pcm4-identity.$$
    ident_log=$card/../pcm4ac-kit/logs/identity-install.txt
    . "$root/identity-check.sh"
    rm -f "$state/identity.sizes"
    ident_now=$(ident_sizes "$root/identity.manifest" 2>/dev/null) || ident_now=
    if [ -z "$ident_now" ]; then
        echo 'Firmware identity sizes could not be read; the first boot checks every file.'
        return 0
    fi
    passed=$prefix/tmp/pcm4-identity.passed
    if [ -f "$passed" ] && [ ! -L "$passed" ] && [ "$(cat "$passed" 2>/dev/null)" = "$ident_now" ]; then
        echo 'Firmware identity checked by this card on this boot; recorded for the first boot.'
    else
        echo 'Checking the firmware identity for the first boot.'
        : > "$ident_cache"
        ident_result=0
        ident_profile "$root/identity.manifest" > "$ident_cache.rows" 2>&1 || ident_result=1
        { mkdir -p "${ident_log%/*}" && cp "$ident_cache.rows" "$ident_log"; } 2>/dev/null ||
            echo 'Could not copy the identity result to the card.'
        rm -f "$ident_cache" "$ident_cache.rows"
        if [ "$ident_result" != 0 ]; then
            echo 'WARNING: firmware files differ from this card. The trial boot will stay wired.'
            return 0
        fi
        echo 'Firmware identity holds; recorded for the first boot.'
    fi
    { echo "$ident_now" > "$state/identity.sizes.tmp" &&
        mv -f "$state/identity.sizes.tmp" "$state/identity.sizes"; } 2>/dev/null ||
        rm -f "$state/identity.sizes.tmp" 2>/dev/null || :
}
record_identity || :
: > "$state/trial.new"
mv -f "$state/trial.new" "$state/trial.pending"
sync
echo 'One wireless trial is staged. Restart PCM to begin the trial.'
