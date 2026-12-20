#!/bin/sh
# Invoked by manage.sh with its shared installer lock held.
# upgrade-check / upgrade (carplay.sh, v0.6.1): like check / apply, but the
# saved rules file may still be the installed build's own copy ($3, verified
# by manage.sh); it is replaced with this card's rules.
set -eu
umask 077
action=$1
card=$2
installed_rules=${3-}
verify=$card/pcm4-verify
. "$card/qnx-tools.sh"
payload=$card/saved-pf
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
system=$prefix/mnt/system
etc=$system/etc
backup=$prefix/mnt/persist/pcm4-cn-pf-originals
rules=pcm4-carplay-pf.conf
profiles='pf.conf pf.mlan0.conf pf.ppp0.conf pf.ecm0.conf'
work=
reader=
writable=0
changed=0

fail() { echo "Saved firewall. $*" >&2; exit 1; }
cleanup() {
    status=$?
    trap - 0
    [ -z "$reader" ] || kill -KILL "$reader" 2>/dev/null || :
    [ -z "$work" ] || rm -rf "$work" || status=1
    if [ "$writable" = 1 ]; then
        sync
        if [ -z "$prefix" ] && ! mount -ur /mnt/system; then
            echo 'Could not return /mnt/system to read-only.' >&2
            status=1
        fi
    fi
    exit "$status"
}
trap cleanup 0
trap 'exit 1' 1 2 15

[ -d "$etc" ] && [ ! -L "$etc" ] || fail 'Factory profile directory unavailable.'
[ ! -L "$backup" ] || fail 'Unexpected backup directory.'
# The same whitelist is required on restore, including the recovery source.
for profile in $profiles; do
    target=$etc/$profile
    [ -f "$target" ] && [ ! -L "$target" ] || fail "Missing regular file $profile."
    if files_match "$target" "$payload/stock/$profile"; then
        case $action in apply|upgrade) changed=1 ;; esac
    elif files_match "$target" "$payload/modified/$profile"; then
        [ "$action" != check-stock ] || fail "$profile is already modified. Reset before testing."
        [ "$action" != restore ] || changed=1
    else
        fail "$profile differs from both known firmware copies."
    fi
    if [ -e "$backup/$profile" ] || [ -L "$backup/$profile" ]; then
        if [ -L "$backup/$profile" ] || ! files_match "$backup/$profile" "$payload/stock/$profile"; then
            [ "$action" = restore ] || fail "Backup of $profile is invalid."
            echo "Using the verified SD recovery copy for $profile."
        fi
    fi
done
if [ -e "$etc/$rules" ] || [ -L "$etc/$rules" ]; then
    [ "$action" != check-stock ] || fail 'A saved CarPlay firewall is present. Reset before testing.'
    [ ! -L "$etc/$rules" ] || fail "$rules is not a regular file."
    if ! files_match "$etc/$rules" "$payload/$rules"; then
        case $action in
            upgrade|upgrade-check)
                [ -n "$installed_rules" ] && files_match "$etc/$rules" "$installed_rules" ||
                    fail "$rules differs from the installed build's rules."
                [ "$action" != upgrade ] || changed=1
                ;;
            *) fail "$rules already exists with different contents." ;;
        esac
    fi
    [ "$action" != restore ] || changed=1
else
    case $action in apply|upgrade) changed=1 ;; esac
fi

case "$action" in
    check|check-stock|upgrade-check) exit 0 ;;
    restore)
        if [ "$changed" = 0 ]; then
            echo 'All four saved firewall profiles already match stock.'
            exit 0
        fi
        ;;
    apply|upgrade)
        [ "$changed" = 1 ] || exit 0
        work=$prefix/ramdisk/var/run/.pcm4-saved-pf.$$
        mkdir "$work"
        pf=$prefix/mnt/app/armle/sbin/pfctl
        [ -x "$pf" ] || pf=$prefix/armle/sbin/pfctl
        {
            echo 'anchor "PCM4WirelessCarPlay" in on uap0 inet from (uap0:network) to any'
            echo "load anchor \"PCM4WirelessCarPlay\" from \"$payload/$rules\""
        } > "$work/check.conf"
        "$pf" -n -R -f "$work/check.conf" </dev/null > "$work/parser.log" 2>&1 &
        reader=$!
        seconds=0
        while [ "$seconds" -lt 5 ] && kill -0 "$reader" 2>/dev/null; do
            sleep 1
            seconds=$((seconds + 1))
        done
        if kill -0 "$reader" 2>/dev/null; then fail 'QNX PF syntax check timed out.'; fi
        result=0
        wait "$reader" || result=$?
        reader=
        if [ "$result" != 0 ]; then
            cat "$work/parser.log" >&2
            fail 'QNX PF rejected the saved anchor syntax.'
        fi
        mkdir -p "$backup"
        for profile in $profiles; do
            if [ ! -f "$backup/$profile" ]; then
                source=$payload/stock/$profile
                if files_match "$etc/$profile" "$source"; then source=$etc/$profile; fi
                # Copy to the persistent volume before publishing the backup.
                tmp=$backup/$profile.new
                [ ! -L "$tmp" ] || fail 'Unexpected backup staging path.'
                rm -f "$tmp"
                cp "$source" "$tmp"
                files_match "$tmp" "$payload/stock/$profile"
                mv -f "$tmp" "$backup/$profile"
            fi
        done
        sync
        ;;
    *) fail 'Unknown profile action.' ;;
esac

probe=$etc/.pcm4-saved-write.$$
if ! mkdir "$probe" 2>/dev/null; then
    [ -z "$prefix" ] && mount -uw /mnt/system ||
        fail 'Could not remount the saved-system volume writable.'
    writable=1
    mkdir "$probe" || fail 'Could not write to the saved-system volume.'
fi
rm -rf "$probe" || fail 'Could not remove the saved-system write probe.'

replace() {
    source=$1
    target=$etc/$2
    files_match "$target" "$source" && return 0
    tmp=$target.pcm4-saved.new
    [ ! -L "$tmp" ] || fail "Unexpected staging path for $2."
    rm -f "$tmp"
    if [ -f "$target" ]; then
        cp -p "$target" "$tmp"
        cat "$source" > "$tmp"
    else
        cp "$source" "$tmp"
        chmod 644 "$tmp"
    fi
    files_match "$source" "$tmp"
    sync
    mv -f "$tmp" "$target"
    files_match "$source" "$target"
    sync
}

if [ "$action" = apply ] || [ "$action" = upgrade ]; then
    replace "$payload/$rules" "$rules"
    for profile in $profiles; do replace "$payload/modified/$profile" "$profile"; done
    echo 'Saved firewall staged and verified. Restart PCM to load it.'
else
    for profile in $profiles; do
        source=$payload/stock/$profile
        if [ ! -L "$backup/$profile" ] && files_match "$backup/$profile" "$source"; then
            source=$backup/$profile
        fi
        replace "$source" "$profile"
    done
    rm -f "$etc/$rules"
    echo 'All four factory firewall profiles restored and verified. Restart PCM to load them.'
fi
