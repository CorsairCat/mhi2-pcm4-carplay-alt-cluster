#!/bin/sh
# Universal card launcher (pcm4-select/select.sh). Every GEM action that uses
# region files comes here first:
#   select.sh wired <wired-*>
#   select.sh wireless <backup|test|install|status|reset|firewall-restore|collect|
#                       carplay-install|carplay-alt-only|carplay-restore|carplay-status>
#   select.sh check            (only check and place the files)
# On MMX it checks the unit against every profile in pcm4-select/profiles/:
# a profile applies only if every file its identity.manifest lists exists with
# a listed sha256. Zero or several matching profiles refuse the action before
# anything changes. With one match, the profile's region files are placed in
# pcm4ac-kit/ and pcm4-wireless/ on the SD card (verified copies; the other
# region's files are never placed there, so they can never reach the unit) and
# the action runs through the unchanged region entry script.
set -eu
export PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin:${PATH:-}
export LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
unset LD_PRELOAD 2>/dev/null || :
umask 022

kind=${1-}
action=${2-}
case "$kind" in
    wired)
        case "$action" in *[!a-z0-9-]*|wired-) exit 2 ;; wired-*) ;; *) exit 2 ;; esac
        ;;
    wireless)
        case "$action" in
            backup|test|install|status|reset|firewall-restore|collect) ;;
            wlan-status|wlan-enable|reboot) ;;
            carplay-install|carplay-alt-only|carplay-restore|carplay-status) ;;
            *) exit 2 ;;
        esac
        ;;
    check) action=check ;;
    *) exit 2 ;;
esac
here=${0%/*}
sd=${here%/*}
ident_prefix=${PCM4_SELECT_ROOT_PREFIX:-}
verify=$sd/pcm4-wireless/pcm4-verify
profiles=$here/profiles
report=$here/detected.txt

handoff() {
    [ "$kind" != check ] || exit 0
    if [ "$kind" = wired ]; then
        exec /bin/sh "$sd/pcm4ac-kit/wired/entry.sh" "$action"
    fi
    exec /bin/sh "$sd/pcm4-wireless/entry.sh" "$action"
}

# The trees in pcm4ac-kit/ and pcm4-wireless/ are complete only after a check.
if [ "${3-}" != --mmx ] && [ -f "${PCM4_SELECT_RCC_MARKER:-/usr/apps/MIBRoot}" ]; then
    # GEM runs on RCC; the unit files are on MMX. SD1 may still be read-only
    # here (MMX remounts it), so a report left by an earlier run may stay: the
    # MMX check tags its report with this run's id and only that one counts.
    rm -f "$report" 2>/dev/null || :
    on -f mmx /bin/sh "$here/select.sh" "$kind" "$action" --mmx "$$" || exit 2
    # Do not rely on on(1) passing the exit status back: go on only when the
    # MMX check of this run matched exactly one profile and placed its files.
    grep -q "^run=$$\$" "$report" 2>/dev/null || exit 2
    grep -q '^Region files for ' "$report" 2>/dev/null || exit 2
    handoff
fi
run_id=
if [ "${3-}" = --mmx ]; then
    case "${4-}" in *[!0-9]*) exit 2 ;; *) run_id=${4-} ;; esac
fi

. "$here/identity-check.sh"

say() { echo "$*"; echo "$*" >> "$report.new"; }
# The PCM often mounts SD1 read-only (errno 30). Same two steps as Verify SD1
# writes (pcm4ac-kit/sd-rw.sh), each checked by a real write: a local remount
# of SD1, then a remount of SD1's own device as listed by df. The subshell
# keeps the shell's "cannot create" message off the screen.
sd_local=${PCM4_SELECT_SD_LOCAL:-/fs/sda0}
mount_cmd=${PCM4_SELECT_MOUNT:-mount}
df_cmd=${PCM4_SELECT_DF:-df}
sd_try() { ( : > "$report.new" ) 2>/dev/null; }
sd_writable() {
    sd_try && return 0
    echo 'SD1 is read-only on this unit; remounting it writable.'
    $mount_cmd -uw "$sd_local" >/dev/null 2>&1 || :
    sd_try && return 0
    device=$($df_cmd 2>/dev/null | awk -v m="$sd_local" '$6 == m {print $1}') || device=
    case "$device" in /dev/*) ;; *) return 1 ;; esac
    case "$device" in *[!a-zA-Z0-9_./-]*) return 1 ;; esac
    $mount_cmd -o remount,rw "$device" "$sd_local" >/dev/null 2>&1 || :
    sd_try
}
if ! sd_writable; then
    echo 'REFUSED: SD1 is read-only and could not be remounted. Nothing was changed.'
    echo 'Eject the card properly on the computer (or let it repair the card),'
    echo 'check the lock switch, keep the card in slot SD1, then try again.'
    exit 2
fi
[ -z "$run_id" ] || echo "run=$run_id" >> "$report.new"
work=$here/.work-$$
rm -rf "$work"
mkdir "$work"
trap 'rm -rf "$work"' 0
# GEM may end the launcher while the files are hashed; finish the check.
trap '' 1 15
trap 'exit 2' 2
ident_cache=$work/digests
: > "$ident_cache"

matched=
count=0
for dir in "$profiles"/*; do
    [ -d "$dir" ] && [ -f "$dir/identity.manifest" ] || continue
    name=${dir##*/}
    if ident_profile "$dir/identity.manifest" > "$work/$name.rows" 2>&1; then
        matched=$name
        count=$((count + 1))
    fi
done

if [ "$count" -ne 1 ]; then
    if [ "$count" -eq 0 ]; then
        say "REFUSED: this unit matches no firmware profile on this card. Nothing was changed."
    else
        say "REFUSED: this unit matches $count firmware profiles on this card. Nothing was changed."
    fi
    for dir in "$profiles"/*; do
        [ -f "$dir/identity.manifest" ] || continue
        name=${dir##*/}
        say "== profile $name ($(sed -n 's/^label=\([A-Za-z0-9_ ./-]*\)$/\1/p' "$dir/profile.conf" | sed -n 1p))"
        while IFS= read -r line; do say "$line"; done < "$work/$name.rows"
    done
    mv -f "$report.new" "$report" 2>/dev/null || :
    exit 2
fi

label=$(sed -n 's/^label=\([A-Za-z0-9_ ./-]*\)$/\1/p' "$profiles/$matched/profile.conf" | sed -n 1p)
rows=$(grep -c '^match ' "$work/$matched.rows") || rows=0
say "Region: $label ($matched). All $rows identity rows of this profile hold; no other profile matches."

refuse_files() {
    say "REFUSED: $1 Run the check again; use a fresh copy of the card if this repeats."
    mv -f "$report.new" "$report" 2>/dev/null || :
    exit 2
}

# Place the profile's region files. The whole list and every source on the
# card are checked first; each placed copy is checked after.
overlay=$profiles/$matched/overlay.sha256
[ -f "$overlay" ] && [ -s "$overlay" ] || refuse_files "$matched has no file list on this card."
while read -r digest rel extra; do
    [ -z "$extra" ] && [ "${#digest}" -eq 64 ] || refuse_files "Bad file list row."
    case "$rel" in ''|/*|*..*|*[!a-zA-Z0-9_./-]*) refuse_files "Bad file list path." ;; esac
    case "$rel" in pcm4ac-kit/*|pcm4-wireless/*) ;; *) refuse_files "Bad file list path." ;; esac
    actual=$(ident_hash "$profiles/$matched/files/$rel") || actual=
    [ "$actual" = "$digest" ] || refuse_files "The card's copy of $rel is damaged."
done < "$overlay"
placed=0
while read -r digest rel extra; do
    source=$profiles/$matched/files/$rel
    target=$sd/$rel
    actual=$(ident_hash "$target") || actual=
    [ "$actual" != "$digest" ] || continue
    mkdir -p "${target%/*}"
    rm -f "$target.new"
    cp "$source" "$target.new" || refuse_files "Could not write $rel to SD1."
    actual=$(ident_hash "$target.new") || actual=
    [ "$actual" = "$digest" ] && mv -f "$target.new" "$target" ||
        { rm -f "$target.new"; refuse_files "SD1 copy of $rel failed verification."; }
    placed=$((placed + 1))
done < "$overlay"
# A region file that only another profile has must not stay in place.
for dir in "$profiles"/*; do
    [ -f "$dir/overlay.sha256" ] && [ "${dir##*/}" != "$matched" ] || continue
    while read -r digest rel extra; do
        case "$rel" in pcm4ac-kit/*|pcm4-wireless/*) ;; *) continue ;; esac
        case "$rel" in *..*) continue ;; esac
        awk_rc=0
        awk -v p="$rel" '$2 == p { found = 1 } END { exit !found }' "$overlay" || awk_rc=$?
        [ "$awk_rc" -eq 0 ] && continue
        [ "$awk_rc" -eq 1 ] || refuse_files "Overlay lookup failed (awk exit $awk_rc)."
        rm -f "$sd/$rel"
    done < "$dir/overlay.sha256"
done
sync
say "Region files for $matched in place ($placed copied, the rest already verified)."
# 0.8.0: the unit runs the profile's known FEC-patched SI (factory.sha256 third
# column): say so here too, before anything is installed (manage.sh warns again).
si_alt=$(awk '$2 == "eso/bin/apps/smartphone_integrator" && NF == 3 { print $3 }' \
    "$profiles/$matched/files/pcm4-wireless/factory.sha256" "$sd/pcm4-wireless/factory.sha256" 2>/dev/null | sed -n 1p) || si_alt=
if [ "${#si_alt}" -eq 64 ]; then
    si_unit=$ident_prefix/mnt/app/eso/bin/apps/smartphone_integrator
    [ ! -f "$ident_prefix/mnt/app/root/pcm4-wireless/wired/smartphone_integrator" ] ||
        si_unit=$ident_prefix/mnt/app/root/pcm4-wireless/wired/smartphone_integrator
    si_sum=$(ident_hash "$si_unit") || si_sum=
    if [ "$si_sum" = "$si_alt" ]; then
        say "WARNING: this car's smartphone_integrator carries a third-party FEC patch."
        say "Enable CarPlay again with M.I.B. (GEM > m.i.b. > add FECs / CP/AA coding,"
        say "FEC 00060800) before using wireless CarPlay, or it may be refused."
    fi
fi
# 0.6.17: the full check above held for this profile. Leave its size record
# (identity-check.sh ident_sizes: the manifest, then every file size) in RAM
# for the installer on this boot (manage.sh test), so the first wireless boot
# skips the hash as later boots do. /tmp does not survive a restart.
passed=$ident_prefix/tmp/pcm4-identity.passed
rm -f "$passed" "$passed.new" 2>/dev/null || :
if ident_sizes "$profiles/$matched/identity.manifest" > "$passed.new" 2>/dev/null; then
    mv -f "$passed.new" "$passed" 2>/dev/null || rm -f "$passed.new" 2>/dev/null || :
else
    rm -f "$passed.new" 2>/dev/null || :
fi
mv -f "$report.new" "$report" 2>/dev/null || :
rm -rf "$work"
trap - 0
if [ "${3-}" = --mmx ]; then
    exit 0
fi
handoff
