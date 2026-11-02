#!/bin/sh
# One shell owns its renderer child. No native supervisor or startup socket.
# Stale ownership files are retained after a hard crash; restart PCM to clear.
set -u
base=/mnt/app/root/pcm4-projection
ram=/tmp
export PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin
export LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
export IPL_CONFIG_DIR=/etc/eso/production
if [ "${LD_PRELOAD+x}" = x ]; then
    unset LD_PRELOAD || { echo 'Cannot clear LD_PRELOAD'; exit 2; }
fi
parent=${1-}
case "$parent" in ''|*[!0-9]*) echo 'Invalid supervisor parent'; exit 2 ;; esac
[ "$parent" -gt 1 ] || exit 2
lock=$ram/pcm4-renderer-supervisor.lock
(set -C; : > "$lock") 2>/dev/null || { echo 'Supervisor lock exists; stop and restart PCM'; exit 2; }
child=
attempt=0
stop_requested=no
retain_lock=no
pause_checked() {
    sleep "$1" && return 0
    echo 'Supervisor delay failed; stopping recovery'
    return 1
}
# Never signal a PID read from a file. This is only our direct child.
stop_child() {
    [ -n "$child" ] || return 0
    if kill -0 "$child" 2>/dev/null; then
        if ! kill -TERM "$child" 2>/dev/null && kill -0 "$child" 2>/dev/null; then
            echo "Cannot terminate renderer: pid=$child; retaining lock"
            retain_lock=yes
            return 1
        fi
        grace=0
        while kill -0 "$child" 2>/dev/null && [ "$grace" -lt 3 ]; do
            pause_checked 1 || { retain_lock=yes; return 1; }
            grace=$((grace+1))
        done
        if kill -0 "$child" 2>/dev/null; then
            if ! kill -KILL "$child" 2>/dev/null && kill -0 "$child" 2>/dev/null; then
                echo "Cannot force renderer exit: pid=$child; retaining lock"
                retain_lock=yes
                return 1
            fi
            grace=0
            while kill -0 "$child" 2>/dev/null && [ "$grace" -lt 3 ]; do
                pause_checked 1 || { retain_lock=yes; return 1; }
                grace=$((grace+1))
            done
        fi
    fi
    # Do not wait on a child still known to be alive, even after successful kill.
    if kill -0 "$child" 2>/dev/null; then
        echo "Renderer exit unconfirmed: pid=$child; retaining lock"
        retain_lock=yes
        return 1
    fi
    wait "$child" 2>/dev/null || :
    child=
}
cleanup() {
    trap '' HUP INT TERM
    if [ "$retain_lock" = no ]; then stop_child || retain_lock=yes; fi
    if [ "$retain_lock" = no ]; then
        rm -f "$lock"
    else
        echo 'Supervisor stopped with ownership uncertain; preserve logs and restart PCM'
    fi
}
trap cleanup EXIT
trap 'stop_requested=yes' HUP INT TERM
# Only this lock owner opens the log. Output is bounded by three launches.
exec > "$ram/pcm4-renderer-supervisor.log" 2>&1 || exit 2
active() {
    [ "$stop_requested" = no ] && kill -0 "$parent" 2>/dev/null &&
        [ -f "$base/enabled" ] && [ -f "$base/autostart" ] &&
        [ ! -e "$ram/pcm4-renderer-stop" ] && [ ! -e "$ram/pcm4-cluster-disable" ]
}
# Only complete, changing snapshots from our current child count as progress.
# Video frame count is deliberately irrelevant: static maps remain healthy.
read_progress() {
    health_pid=; health_time=; health_end=; health_header=
    # QNX RAM objects may be S_IFNAM, not S_IFREG. ls metadata does not open
    # their contents. Accept that documented type; reject FIFOs/devices/dirs.
    # The trusted renderer writes in place. Replacement by another writer
    # between test and open remains outside this shell-only I/O guarantee.
    if [ ! -f "$ram/pcm4-runtime-health.txt" ]; then
        health_listing=$(ls -ldn "$ram/pcm4-runtime-health.txt" 2>/dev/null) || return 1
        case "$health_listing" in n?????????' '*) ;; *) return 1 ;; esac
    fi
    [ -r "$ram/pcm4-runtime-health.txt" ] || return 1
    health_lines=0
    {
        IFS= read -r health_header || return 1
        while IFS='=' read -r key value; do
            health_lines=$((health_lines+1))
            [ "$health_lines" -le 64 ] || return 1
            case "$key" in
                pid) health_pid=$value ;;
                monotonic_ms) health_time=$value ;;
                END1) health_end=yes ;;
            esac
        done
    } < "$ram/pcm4-runtime-health.txt"
    [ "$health_header" = PCM4HEALTH1 ] && [ "$health_pid" = "$child" ] &&
        [ "$health_end" = yes ] || return 1
    case "$health_time" in ''|*[!0-9]*) return 1 ;; esac
}
echo "PCM4 shell supervisor starting: owner=$parent supervisor=$$ limit=3 timeout_ticks=15"
while active; do
    [ "$attempt" -lt 3 ] || { echo 'Launch limit reached; restart PCM for another run'; exit 1; }
    attempt=$((attempt+1))
    echo "Renderer launch $attempt"
    "$base/pcm4-projection-runtime" --enable /armle/lib/libnvss_video.so --owner-pid "$parent" --supervisor-pid "$$" < /dev/null > /dev/null 2>&1 &
    child=$!
    echo "Renderer requested: pid=$child; waiting for progress"
    last_progress=
    stale=0
    progress_seen=no
    while kill -0 "$child" 2>/dev/null; do
        pause_checked 1 || exit 2
        if ! active; then echo 'Stop or owner loss; terminating renderer'; stop_child || exit 2; exit 0; fi
        if read_progress && [ "$health_time" != "$last_progress" ]; then
            last_progress=$health_time
            stale=0
            if [ "$progress_seen" = no ]; then echo "Renderer progress confirmed: pid=$child"; progress_seen=yes; fi
        else
            stale=$((stale+1))
        fi
        if [ "$stale" -ge 15 ]; then
            echo "Renderer progress timeout: pid=$child ticks=$stale; terminating child"
            stop_child || exit 2
            break
        fi
    done
    if [ -n "$child" ]; then
        if wait "$child"; then result=0; else result=$?; fi
        echo "Renderer exited: $result"
        child=
    fi
    if active && [ "$attempt" -lt 3 ]; then pause_checked 2 || exit 2; fi
done
echo 'PCM4 shell supervisor stopped'
