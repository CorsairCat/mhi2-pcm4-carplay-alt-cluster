#!/bin/sh
# Original GEM dispatcher. All application work executes on MMX.
set -eu
readonly_app() {
    failed=0
    sync || failed=1
    mount -ur /mnt/app || failed=1
    [ "$failed" = 0 ] || { echo 'Application flush/read-only cleanup failed'; return 2; }
}
base=/net/mmx/fs/sda0/pcm4-tests
export PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin:/mnt/app/media/gracenote/bin:/mnt/app/armle/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin
export LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
export IPL_CONFIG_DIR=/etc/eso/production
if [ "${LD_PRELOAD+x}" = x ]; then
    unset LD_PRELOAD || { echo 'Cannot clear LD_PRELOAD'; exit 2; }
fi
[ "$(uname -s)" = QNX ] || { echo 'QNX required'; exit 2; }
if [ "${1-}" != --mmx ]; then
    if [ -f /usr/apps/MIBRoot ]; then
        exec on -f mmx /bin/sh "$base/action.sh" --mmx "${1-}"
    fi
    # GEM normally executes on MMX already; avoid a needless self-Qnet launch.
    set -- --mmx "$@"
fi
shift
[ ! -f /usr/apps/MIBRoot ] || { echo 'Refusing application work on RCC'; exit 2; }
cd "$base"
mkdir -p logs state
control=/mnt/app/root/pcm4-projection/control.sh
action=${1-}
case "$action" in
  stop)
    : > state/stop
    if [ -f "$control" ]; then
        : > /tmp/pcm4-cluster-disable
        if mkdir state/action.lock 2>/dev/null; then
            trap '"$base/pcm4tools.exe" rmdir state/action.lock' EXIT
            (mount -uw /mnt/app; trap 'readonly_app || exit 2' EXIT; sh "$control" disable)
        else
            echo 'Maintenance action running: stop/Java release requested; retry Disable after it finishes.'
            exit 2
        fi
    fi
    echo 'Stop/Java release requested. Wait for worker completion; inspect Status.'
    echo 'Restart PCM manually to remove loaded hooks. Logs/backups retained.'
    exit 0 ;;
  status)
    echo 'Use at your own risk; not tested on a real car.'
    if [ -f /mnt/app/root/pcm4-projection/cluster-view ]; then
        echo 'Saved cluster view:'; cat /mnt/app/root/pcm4-projection/cluster-view
    else echo 'Saved cluster view: map-card (default)'; fi
    for setting in speed-limit arrival-info turn-card-placement; do
        if [ -f "/mnt/app/root/pcm4-projection/$setting" ]; then
            echo "Saved $setting:"; cat "/mnt/app/root/pcm4-projection/$setting"
        else echo "Saved $setting: iPhone default (no URL override)"; fi
    done
    for item in state/action.lock state/worker.lock state/stop /mnt/app/root/pcm4-projection/enabled /mnt/app/root/pcm4-projection/autostart /tmp/pcm4-renderer-supervisor.lock /tmp/pcm4-renderer-stop /tmp/pcm4-cluster-ready; do
        if [ -e "$item" ]; then echo "PRESENT: $item"; else echo "ABSENT: $item"; fi
    done
    [ ! -f state/last-result ] || cat state/last-result
    [ ! -f state/last-pattern-result ] || cat state/last-pattern-result
    [ ! -f state/last-worker-result ] || cat state/last-worker-result
    [ ! -e /tmp/pcm4-cluster-ready ] || cat /tmp/pcm4-cluster-ready
    [ ! -e /tmp/pcm4-renderer-supervisor.log ] || tail -n 20 /tmp/pcm4-renderer-supervisor.log
    for trace in /tmp/pcm4-hook.log /tmp/pcm4-runtime.log /tmp/pcm4-hmi.log; do
        [ ! -e "$trace" ] || tail -n 20 "$trace"
    done
    for health in /tmp/pcm4-supervisor-health.txt /tmp/pcm4-source-health.txt /tmp/pcm4-video-health.txt /tmp/pcm4-runtime-health.txt /tmp/pcm4-hmi-health.txt; do
        [ ! -e "$health" ] || cat "$health"
    done
    for receipt in state/baseline-path state/backup-path state/pending-backup-path state/export-path /mnt/app/root/pcm4-projection/backup-path; do
        if [ -f "$receipt" ]; then echo "$receipt:";cat "$receipt";fi
    done
    exit 0 ;;
  worker) echo "Worker bootstrap: kind=${2-} supervisor=$$ cwd=$PWD" ;;
  *)
    mkdir state/action.lock 2>/dev/null || { echo 'Action running or stale lock after restart; inspect logs.'; exit 2; }
    trap '"$base/pcm4tools.exe" rmdir state/action.lock' EXIT
    log="$base/logs/$("$base/pcm4tools.exe" stamp)-$$-$action.txt"
    echo "Running $action; log: $log"
    set +e
    sh "$base/dispatch.sh" "$action" > "$log" 2>&1
    result=$?
    set -e
    echo "$action exit=$result log=$log" > state/last-result
    cat "$log"
    exit "$result" ;;
esac
# Only this supervisor signals its own freshly spawned child; no saved-PID kills.
[ -d state/worker.lock ] || { echo 'Worker refused: worker lock missing'; exit 2; }
trap '' HUP
child=
cleanup() {
    trap '' HUP INT TERM
    if [ -n "$child" ]; then kill -TERM "$child" 2>/dev/null || :; wait "$child" 2>/dev/null || :; fi
    rm -f state/worker.lock/pid
    "$base/pcm4tools.exe" rmdir state/worker.lock
}
trap cleanup EXIT
trap 'exit 1' INT TERM
[ ! -e state/stop ] || { echo 'Worker refused: stop requested'; exit 2; }
case "${2-}" in
  pattern)
    [ -f stage2-reviewed ] || exit 2
    sh "$base/pattern-context.sh" & ;;
  renderer) sh -x "$control" renderer & ;;
  *) exit 2 ;;
esac
child=$!
echo "Worker child started: kind=${2-} pid=$child"
echo "$child" > state/worker.lock/pid
while kill -0 "$child" 2>/dev/null; do
    [ ! -f state/stop ] || exit 0
    sleep 1
done
set +e
wait "$child"
result=$?
set -e
child=
echo "Worker finished: exit=$result"
echo "${2-} worker exit=$result" > state/last-worker-result
exit "$result"
