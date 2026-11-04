#!/bin/sh
# Complete Stage6/7 install and stock recovery; no prerequisite stage or test gates.
set -eu
here=$(CDPATH= cd "$(dirname "$0")" && pwd)
base=$(CDPATH= cd "$here/.." && pwd)
prefix=${PCM4_STAGE6_ROOT-}
if [ "$(uname -s)" = QNX ]; then
    [ -z "$prefix" ] && [ ! -f /usr/apps/MIBRoot ] || exit 2
else
    [ "${PCM4_STAGE6_TEST-}" = 1 ] && [ -n "$prefix" ] || exit 2
    export PCM4_INSTALL_TEST=1 PCM4_INSTALL_ROOT="$prefix"
fi
app=$prefix/mnt/app/root/pcm4-projection
jar=$prefix/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar
state=$base/state
registry=$here/known-variants.manifest
previous_settings=
verify=$base/integration/pcm4-verify
mkdir -p "$state" "$base/backups"
fail(){ echo "$*" >&2;exit 2; }
digest(){ "$verify" "$1"; }
readonly_app(){
    failed=0;sync || failed=1;mount -ur /mnt/app || failed=1
    [ "$failed" = 0 ]
}
stamp(){
    if [ -n "$prefix" ];then date +%Y%m%d-%H%M%S;else "$base/pcm4tools.exe" stamp;fi
}
# Entire workflow owns one mount scope, including rollback/cleanup on failure.
if [ -z "$prefix" ]; then
    mount -uw /mnt/app || exit 2
    trap 'readonly_app || exit 2' EXIT
fi
known(){
    target=$1;actual=$(digest "$2")
    while IFS='|' read -r path hash; do
        [ "$target" != "$path" ] || [ "$actual" != "$hash" ] || return 0
    done < "$registry"
    fail "Unknown modified file; retained for review: $target"
}
preflight_existing(){
    # Check every executable that this workflow may remove, including ones not
    # listed by an older stage's backup manifest. Unknown edits are never erased.
    for name in libpcm4-carplay.so pcm4-projection-runtime pcm4-verify control.sh supervisor.sh pcm4-supervisor; do
        [ ! -e "$app/$name" ] || known "/mnt/app/root/pcm4-projection/$name" "$app/$name"
    done
    [ ! -e "$jar" ] || known /mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar "$jar"
    for name in dio_manager lsd.sh; do
        case "$name" in dio_manager) target=/mnt/app/eso/bin/apps/dio_manager;;lsd.sh) target=/mnt/app/eso/hmi/lsd/lsd.sh;;esac
        known "$target" "$prefix$target"
    done
}
stop_all(){
    : > "$prefix/tmp/pcm4-cluster-disable"
    : > "$prefix/tmp/pcm4-renderer-stop"
    : > "$state/stop"
    rm -f "$app/enabled" "$app/autostart"
    tries=0
    while :; do
        active=0
        if [ -z "$prefix" ]; then
            pidin ar > "$state/complete-processes.txt" || fail 'Cannot establish process state'
            while IFS= read -r line; do
                case "$line" in *pcm4-projection-runtime*|*pcm4-supervisor*|*pcm4-render-test*|*'/pcm4-projection/supervisor.sh'*|*pattern-context.sh*) active=1;;esac
            done < "$state/complete-processes.txt"
        fi
        if [ "$active" = 0 ] && [ ! -e "$prefix/tmp/pcm4-renderer-supervisor.lock" ]; then break;fi
        tries=$((tries+1));[ "$tries" -le 10 ] || fail 'Stop requested; process/lock remains. Restart PCM, then retry this action. No binaries replaced.'
        sleep 1
    done
}
backup_path(){
    # Internal receipt is authoritative; an SD receipt alone may belong to a
    # different vehicle. Only fall back after interrupted/restored installation.
    if [ -f "$app/backup-path" ]; then backup=$(cat "$app/backup-path")
    elif [ -f "$state/complete-backup-path" ]; then backup=$(cat "$state/complete-backup-path")
    elif [ -f "$state/backup-path" ]; then backup=$(cat "$state/backup-path")
    elif [ -f "$state/pending-backup-path" ]; then backup=$(cat "$state/pending-backup-path")
    else fail 'No verified stock-backup receipt; originals will not be guessed';fi
    case "$backup" in "$prefix"/mnt/app/root/pcm4-backup-*) ;; *) fail 'Invalid backup receipt';;esac
}
stock_launchers(){
    "$verify" "$prefix/mnt/app/eso/bin/apps/dio_manager" 0d81a2180cc684a2ae4e448523815f094e3550f65f3780827f7b84be65e31706
    "$verify" "$prefix/mnt/app/eso/hmi/lsd/lsd.sh" 9fc01988ea168c7dd84357d5daed1fe685fc7d7dcd87c0bd56c3f096a92e3234
}
stock_check(){ stock_launchers && [ ! -e "$jar" ] && [ ! -e "$app" ]; }
restore_all(){
    if stock_launchers >/dev/null 2>&1 && [ ! -e "$jar" ]; then
        preflight_existing;stop_all
        if [ -d "$app" ];then
            backup=$prefix/mnt/app/root/pcm4-backup-cleanup-$(stamp)-$$
            mkdir "$backup";mv "$app" "$backup/remaining-project";previous_settings=$backup/remaining-project
        fi
        stock_check || fail 'Stock residue cleanup failed'
        echo 'PASS: stock launchers already present; residual project files archived.'
        return
    fi
    backup_path
    # Validate originals before stopping or restoring anything.
    sh "$base/integration/install.sh" --verify-backup "$backup"
    preflight_existing
    stop_all
    sh "$base/integration/install.sh" --restore-known "$backup" "$registry"
    # Preserve all remaining project preferences/binaries (including later-stage
    # files absent from old manifests) in the recovery directory, never rm -rf.
    if [ -e "$jar" ]; then mv "$jar" "$backup/remaining-addon-$$.jar";fi
    if [ -d "$app" ]; then
        previous_settings=$backup/remaining-project-$$
        mv "$app" "$previous_settings"
    fi
    stock_check || fail 'Stock post-check failed; inspect recovery backup'
    echo "$backup" > "$state/complete-backup-path"
    rm -f "$state/backup-path" "$state/pending-backup-path" "$state/stage6-installed"
    echo 'PASS: stock launchers restored; all project on-unit addon files archived.'
    echo 'Private DB keys remain unused; no OEM database/factory reset performed.'
}
case "${1-}" in
  stage6-stop-all) stop_all;echo 'Stopped/disabled. Restart PCM if a process/lock did not exit.';exit 0;;
  stage6-revert-stock|stage7-revert-stock)
    if stock_check >/dev/null 2>&1; then echo 'PASS: already stock; nothing removed.';exit 0;fi
    restore_all
    echo 'Restart PCM now to unload previously loaded Java/native hooks.';exit 0;;
  stage6-install-all) full=$here/full;page=off;;
  stage7-install-all) full=$base/stage7/full;page=add;;
  *) fail 'Unknown complete-install action';;
esac
# Verify ALL new files before touching the existing installation.
sh "$full/install.sh" --check-payload
if ! stock_check >/dev/null 2>&1; then restore_all;fi
stop_all
mkdir -p "$prefix/mnt/app/root"
backup=$prefix/mnt/app/root/pcm4-backup-complete-$(stamp)-$$
echo "$backup" > "$state/pending-backup-path"
sh "$full/install.sh" --install "$backup"
echo "$backup" > "$state/complete-backup-path"
echo "$backup" > "$state/backup-path"
rm -f "$state/pending-backup-path"
# These flags take effect at next boot. Keep current RAM stop/disable flags:
# do not reactivate old hooks while their on-disk replacements await restart.
# Preserve only user preferences when switching/upgrading; never carry old
# executables or enable flags forward. A fresh install uses the selected tall area.
for name in cluster-view speed-limit arrival-info turn-card-placement safe-area.conf cluster-knob; do
    if [ -n "$previous_settings" ] && [ -f "$previous_settings/$name" ];then
        cp "$previous_settings/$name" "$app/$name";chmod 644 "$app/$name"
    fi
done
if [ ! -f "$app/safe-area.conf" ];then cp "$here/safe-area/custom.conf" "$app/safe-area.conf";fi
echo "${1%%-install-all}" > "$app/complete-install"
echo full > "$app/stage6-db-enabled"
: > "$app/initialize-settings"
if [ "$page" = add ];then echo add > "$app/stage7-page-enabled";fi
: > "$app/enabled";: > "$app/autostart"
export_path=$base/backups/complete-$(stamp)-$$
sh "$full/install.sh" --export-backup "$backup" "$export_path"
echo "$export_path" > "$state/export-path"
echo "PASS: full install; CAR settings page=$page; auto-render enabled for NEXT PCM boot."
echo "Stock backup: $backup; SD recovery export: $export_path"
echo 'Restart PCM now, reconnect CarPlay, and check the cluster. No prior stages or manual DB migration required.'
