#!/bin/sh
# Original application backup/install/restore. Caller controls mounts and restart.
set -eu
cd "$(dirname "$0")"
base=$PWD
prefix=${PCM4_INSTALL_ROOT-}
if [ "$(uname -s)" != QNX ]; then
    [ "${PCM4_INSTALL_TEST-}" = 1 ] && [ -n "$prefix" ] || { echo 'Requires QNX; host tests need an isolated root.' >&2; exit 2; }
else
    [ -z "$prefix" ] || { echo 'Alternate root is a host-test option only.' >&2; exit 2; }
fi
verify=$base/pcm4-verify
known_variants=
fail() { echo "$*" >&2; exit 2; }
hex() { [ "${#1}" = 64 ] && case "$1" in *[!0-9a-f]*) return 1 ;; *) return 0 ;; esac; }
validate_manifest() {
    seen='|';count=0
    while IFS='|' read -r source target mode expected original extra; do
        [ -n "$source" ] && [ -z "$extra" ] || fail 'Invalid manifest row'
        case "$seen" in *"|$source|"*) fail 'Duplicate manifest target' ;; esac
        seen="$seen$source|";count=$((count+1))
        case "$source" in
          dio_manager) dest=/mnt/app/eso/bin/apps/dio_manager; old=0d81a2180cc684a2ae4e448523815f094e3550f65f3780827f7b84be65e31706 ;;
          lsd.sh) dest=/mnt/app/eso/hmi/lsd/lsd.sh; old=9fc01988ea168c7dd84357d5daed1fe685fc7d7dcd87c0bd56c3f096a92e3234 ;;
          libpcm4-carplay.so|pcm4-projection-runtime|pcm4-verify|control.sh|supervisor.sh|pcm4-supervisor) dest=/mnt/app/root/pcm4-projection/$source; old=NEW ;;
          pcm4-cluster-addon.jar) dest=/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar; old=NEW ;;
          *) fail 'Unknown manifest target' ;;
        esac
        [ "$target" = "$dest" ] && [ "$original" = "$old" ] || fail 'Manifest path/baseline mismatch'
        hex "$expected" || fail 'Invalid SHA256'
        if [ "$source" = pcm4-cluster-addon.jar ]; then [ "$mode" = 644 ]; else [ "$mode" = 755 ]; fi || fail 'Invalid target mode'
    done < "$1"
    for name in dio_manager lsd.sh libpcm4-carplay.so pcm4-projection-runtime pcm4-verify control.sh pcm4-cluster-addon.jar; do
        case "$seen" in *"|$name|"*) ;; *) fail 'Incomplete manifest' ;; esac
    done
    [ "$count" = 7 ] || [ "$count" = 8 ] || [ "$count" = 9 ] || fail 'Unexpected manifest size'
}
check_payload() {
    validate_manifest "$base/manifest"
    # New installations require the shell supervisor; legacy manifests remain recoverable.
    # validate_manifest also accepts historical manifests for sealed recovery.
    for required in supervisor.sh; do
        case "$seen" in *"|$required|"*) ;; *) fail 'Missing automatic supervisor payload' ;; esac
    done
    [ ! -e "$prefix/mnt/app/root/pcm4-projection/backup-path" ] || fail 'Existing installation receipt: review/restore before installing'
    for flag in enabled autostart; do
        [ ! -e "$prefix/mnt/app/root/pcm4-projection/$flag" ] || fail 'Disable prior candidate first'
    done
    while IFS='|' read -r source target mode expected original; do
        "$verify" "$base/$source" "$expected"
        if [ "$original" = NEW ]; then
            [ ! -e "$prefix$target" ] || fail "Target already exists: $target"
        else "$verify" "$prefix$target" "$original"; fi
    done < "$base/manifest"
}
verify_backup() {
    directory=$1
    [ -d "$directory" ] && [ -f "$directory/manifest" ] || fail 'Missing backup manifest'
    validate_manifest "$directory/manifest"
    if [ -f "$directory/recovery.sha256" ]; then
        seen='|';count=0
        while IFS='|' read -r name digest extra; do
            case "$name" in install.sh|pcm4-verify|manifest|dio_manager.original|lsd.sh.original) ;; *) fail 'Invalid recovery member' ;; esac
            case "$seen" in *"|$name|"*) fail 'Duplicate recovery member' ;; esac
            seen="$seen$name|";count=$((count+1))
            [ -z "$extra" ] && hex "$digest" || fail 'Invalid recovery checksum'
            "$verify" "$directory/$name" "$digest"
        done < "$directory/recovery.sha256"
        [ "$count" = 5 ] || fail 'Incomplete recovery checksums'
    else echo 'Legacy r4/r5 backup: validating originals; export it to create a self-contained recovery copy.'; fi
    while IFS='|' read -r source target mode expected original; do
        [ "$original" = NEW ] || "$verify" "$directory/$source.original" "$original"
    done < "$directory/manifest"
}
seal_backup() {
    directory=$1
    for name in install.sh pcm4-verify manifest dio_manager.original lsd.sh.original; do
        digest=$("$verify" "$directory/$name")
        echo "$name|$digest"
    done > "$directory/recovery.sha256"
    verify_backup "$directory"
}
make_backup() {
    directory=$1
    case "$directory" in /*) ;; *) fail 'Absolute NEW backup directory required' ;; esac
    [ ! -e "$directory" ] || fail 'Backup directory must be new'
    mkdir "$directory"
    cp "$base/manifest" "$directory/manifest"
    cp "$base/install.sh" "$directory/install.sh"
    cp "$verify" "$directory/pcm4-verify"
    chmod 755 "$directory/install.sh" "$directory/pcm4-verify"
    while IFS='|' read -r source target mode expected original; do
        [ "$original" = NEW ] || cp -p "$prefix$target" "$directory/$source.original"
    done < "$base/manifest"
    seal_backup "$directory"
    : > "$directory/prepared"
    echo "Verified recovery backup: $directory"
}
quiet() {
    [ ! -e "$prefix/tmp/pcm4-renderer-supervisor.lock" ] || fail 'Automatic supervisor still active/stale; stop and inspect before restoring'
    if [ -z "$prefix" ]; then
        list=/tmp/pcm4-restore-processes.$$
        pidin ar > "$list" || { rm -f "$list"; fail 'Cannot establish renderer quiescence'; }
        active=0
        while IFS= read -r line; do
            case "$line" in *pcm4-projection-runtime*|*pcm4-supervisor*|*'/pcm4-projection/supervisor.sh'*) active=1 ;; esac
        done < "$list"
        rm -f "$list"
        [ "$active" = 0 ] || fail 'Renderer/supervisor still running; stop or restart manually'
    fi
}
known_current() {
    [ -n "$known_variants" ] || return 1
    current_hash=$("$verify" "$prefix$target") || return 1
    while IFS='|' read -r known_target known_hash extra; do
        [ -z "$extra" ] && hex "$known_hash" || fail 'Invalid known-variant registry'
        if [ "$known_target" = "$target" ] && [ "$known_hash" = "$current_hash" ]; then return 0; fi
    done < "$known_variants"
    return 1
}
check_current() {
    while IFS='|' read -r source target mode expected original; do
        if [ -e "$prefix$target" ]; then
            if ! "$verify" "$prefix$target" "$expected" 2>/dev/null; then
                if [ "$original" != NEW ] && "$verify" "$prefix$target" "$original" 2>/dev/null; then :
                else known_current || fail "Unrecognized later edit: $target";fi
            fi
        fi
    done < "$1/manifest"
}
restore_files() (
    directory=$1
    candidate=
    trap '[ -z "$candidate" ] || rm -f "$candidate"' EXIT
    rm -f "$prefix/mnt/app/root/pcm4-projection/enabled" "$prefix/mnt/app/root/pcm4-projection/autostart"
    : > "$prefix/tmp/pcm4-renderer-stop"
    : > "$prefix/tmp/pcm4-cluster-disable"
    # Restore and verify ALL stock dependencies before removing ANY addon.
    while IFS='|' read -r source target mode expected original; do
        rm -f "$prefix$target.pcm4-new-$$"
        if [ "$original" != NEW ]; then
            candidate="$prefix$target.pcm4-restore-$$"
            cp -p "$directory/$source.original" "$candidate"
            chmod "$mode" "$candidate"
            "$verify" "$candidate" "$original"
            mv "$candidate" "$prefix$target"
            "$verify" "$prefix$target" "$original"
        fi
    done < "$directory/manifest"
    while IFS='|' read -r source target mode expected original; do
        if [ "$original" = NEW ] && [ -e "$prefix$target" ]; then
            # Keep removed candidate files in recovery backup; never overwrite them.
            removed=$directory/$source.removed
            removed_hash=$("$verify" "$prefix$target")
            if [ "$removed_hash" != "$expected" ]; then removed=$removed.$removed_hash;fi
            if [ -e "$removed" ]; then
                "$verify" "$removed" "$removed_hash"
                rm -f "$prefix$target"
            else mv "$prefix$target" "$removed"; fi
        fi
    done < "$directory/manifest"
    rm -f "$prefix/mnt/app/root/pcm4-projection/backup-path"
    : > "$directory/restored"
)
case "${1-}" in
  --check-payload)
    [ "$#" = 1 ];validate_manifest "$base/manifest"
    while IFS='|' read -r source target mode expected original; do "$verify" "$base/$source" "$expected";done < "$base/manifest"
    echo 'PASS: complete payload identities; no target changes.' ;;
  --check) [ "$#" = 1 ]; check_payload; echo 'PASS: payload and baseline identities; unchanged.' ;;
  --backup)
    [ "$#" = 2 ]; check_payload; make_backup "$2" ;;
  --verify-backup)
    [ "$#" = 2 ]; verify_backup "$2"; echo 'PASS: recovery snapshot verified.' ;;
  --check-restore)
    [ "$#" = 2 ];verify_backup "$2";check_current "$2";echo 'PASS: restore identities; no changes applied.' ;;
  --export-backup)
    [ "$#" = 3 ]; verify_backup "$2"
    case "$3" in /*) ;; *) fail 'Absolute NEW export directory required' ;; esac
    [ ! -e "$3" ] || fail 'Export directory must be new'
    mkdir "$3"
    for name in manifest dio_manager.original lsd.sh.original; do cp -p "$2/$name" "$3/$name"; done
    # Current recovery code handles the source backup manifest, including legacy r4/r5.
    cp "$base/install.sh" "$3/install.sh";cp "$verify" "$3/pcm4-verify"
    chmod 755 "$3/install.sh" "$3/pcm4-verify"
    seal_backup "$3"
    echo "Self-contained export: $3" ;;
  --install)
    [ "$#" = 2 ];check_payload;quiet
    backup=$2
    if [ -e "$backup" ]; then
        verify_backup "$backup"
        [ -f "$backup/prepared" ] && [ ! -e "$backup/installed" ] && [ ! -e "$backup/restored" ] || fail 'Backup is not an unused prepared snapshot'
        "$verify" "$backup/manifest" "$("$verify" "$base/manifest")" || fail 'Prepared backup belongs to another payload'
    else make_backup "$backup"; fi
    trap 'trap - EXIT HUP INT TERM; restore_files "$backup"; echo "Installation failed; recovery snapshot retained: $backup" >&2; exit 1' EXIT HUP INT TERM
    while IFS='|' read -r source target mode expected original; do
        directory=$(dirname "$prefix$target");mkdir -p "$directory"
        candidate="$prefix$target.pcm4-new-$$"
        cp "$base/$source" "$candidate";chmod "$mode" "$candidate"
        "$verify" "$candidate" "$expected";mv "$candidate" "$prefix$target"
    done < "$base/manifest"
    echo "$backup" > "$prefix/mnt/app/root/pcm4-projection/backup-path"
    : > "$backup/installed"
    trap - EXIT HUP INT TERM
    echo "Installed DISABLED; self-contained recovery: $backup"
    echo 'Copy/export backup off-unit before enabling; restart manually.' ;;
  --restore|--restore-known)
    if [ "$1" = --restore-known ]; then
        [ "$#" = 3 ] && [ -f "$3" ] || fail 'Known-variant registry required'
        known_variants=$3
    else [ "$#" = 2 ];fi
    backup=$2
    verify_backup "$backup";check_current "$backup";quiet
    restore_files "$backup"
    echo 'Originals restored; addons retained in backup. Restart PCM manually.' ;;
  *) fail 'usage: install.sh --check | --backup NEW | --verify-backup BACKUP | --export-backup BACKUP NEW | --install BACKUP | --restore BACKUP' ;;
esac
