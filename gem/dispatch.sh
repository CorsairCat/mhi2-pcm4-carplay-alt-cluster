#!/bin/sh
# Invoked by action.sh on MMX, with cwd at the SD project folder.
set -eu
readonly_app() {
    failed=0
    sync || failed=1
    mount -ur /mnt/app || failed=1
    [ "$failed" = 0 ] || { echo 'Application flush/read-only cleanup failed'; return 2; }
}
control=/mnt/app/root/pcm4-projection/control.sh
automatic_idle() {
    # A stale shell lock requires a PCM restart; never guess from a saved PID.
    [ ! -e /tmp/pcm4-renderer-supervisor.lock ]
}
idle() {
    [ ! -d state/worker.lock ] && automatic_idle || { echo 'Stop existing manual/automatic worker first'; exit 2; }
}
verify_installed() {
    while IFS='|' read -r source target mode expected original; do
        integration/pcm4-verify "$target" "$expected" || { echo "Installed candidate differs: $source; install the matching release first"; exit 2; }
    done < integration/manifest
}
reviewed() { [ -f stage2-reviewed ] || { echo 'Host review of Stage1 required before live graphics/install'; exit 2; }; }
write_app() (
    # Explicit GEM install/restore actions temporarily remount app read-write.
    mount -uw /mnt/app || exit 2
    trap 'readonly_app || exit 2' EXIT
    sh integration/install.sh "$@" || exit "$?"
)
recover_worker_lock() {
    [ -d state/worker.lock ] || return 0
    # Called under action.sh's maintenance lock. Never signal a saved PID.
    [ -d state/action.lock ] || { echo 'Lock recovery requires the serialized menu action'; return 2; }
    automatic_idle || { echo 'Automatic supervisor active or ownership check failed; stop/restart first'; return 2; }
    snapshot="$PWD/logs/$("$PWD/pcm4tools.exe" stamp)-$$-worker-lock-processes.txt"
    pidin ar > "$snapshot" 2>&1 || { echo "Process query failed; worker lock retained: $snapshot"; return 2; }
    saved=
    [ ! -f state/worker.lock/pid ] || saved=$(cat state/worker.lock/pid)
    case "$saved" in ''|*[!0-9]*) echo 'Missing/invalid worker PID; lock retained for review'; return 2 ;; esac
    # Require both the kernel and this dispatch shell in a strictly parsed
    # snapshot. Any error/continuation/unknown line fails closed. Retain the
    # lock if its PID exists, including PID reuse, or any known worker exists.
    if awk -v own="$$" -v saved="$saved" '
        /^[ \t]*$/ { next }
        tolower($1) == "pid" && NF > 1 { next }
        $1 !~ /^[0-9]+$/ || NF < 2 { bad=1; next }
        {
            if ($1 == 1) kernel=1
            if ($1 == own) self=1
            if ($1 == saved) busy=1
            if ($0 ~ /pcm4-projection-runtime|pcm4-supervisor|pcm4-render-test|pattern-context[.]sh/ ||
                $0 ~ /action[.]sh.*worker/ || $0 ~ /control[.]sh.*renderer/ ||
                $0 ~ /pcm4-projection\/supervisor[.]sh/) busy=1
        }
        END { if (bad || !kernel || !self || busy) exit 2 }
    ' "$snapshot"; then
        archive="state/stale-worker-$("$PWD/pcm4tools.exe" stamp)-$$"
        [ ! -e "$archive" ] || return 2
        mv state/worker.lock "$archive"
        echo "Inactive worker lock archived: $archive; process evidence: $snapshot"
    else
        echo "Live worker/PID or incomplete process evidence; lock retained: $snapshot"
        return 2
    fi
}
launch() {
    recover_worker_lock
    idle
    rm -f state/stop
    mkdir state/worker.lock
    log="$PWD/logs/$("$PWD/pcm4tools.exe" stamp)-$$-$1-worker.txt"
    echo "Worker launch: kind=$1; startup trace follows" > "$log"
    (trap '' HUP; exec sh -x "$PWD/action.sh" --mmx worker "$1") < /dev/null >> "$log" 2>&1 &
    launched=$!
    sleep 1
    if ! kill -0 "$launched" 2>/dev/null; then
        if wait "$launched"; then result=0; else result=$?; fi
        echo "Worker exited during startup: exit=$result; log: $log"
        cat "$log"
        return 2
    fi
    echo "Worker requested; inspect Status and $log. Launch alone is not a PASS."
}
get_backup() {
    internal=/mnt/app/root/pcm4-projection/backup-path
    if [ -f state/backup-path ]; then
        backup=$(cat state/backup-path)
        if [ -f "$internal" ] && [ "$(cat "$internal")" != "$backup" ]; then
            echo 'SD/internal backup receipts disagree; stop for review.' >&2;return 2
        fi
    elif [ -f "$internal" ]; then backup=$(cat "$internal")
    elif [ -f state/pending-backup-path ]; then backup=$(cat state/pending-backup-path)
    else echo 'No installation receipt. Use original SD or select the exact backup through a shell.' >&2;return 2; fi
    case "$backup" in /mnt/app/root/pcm4-backup-*) ;; *) echo 'Invalid backup receipt' >&2;return 2 ;; esac
    echo "$backup"
}
export_backup() {
    mkdir -p backups
    export_path="$PWD/backups/recovery-$("$PWD/pcm4tools.exe" stamp)-$$"
    sh integration/install.sh --export-backup "$1" "$export_path"
    echo "$export_path" > state/export-path
}
stop_for_restore() {
    : > state/stop
    : > /tmp/pcm4-renderer-stop
    : > /tmp/pcm4-cluster-disable
    (mount -uw /mnt/app;trap 'readonly_app || exit 2' EXIT
     rm -f /mnt/app/root/pcm4-projection/enabled /mnt/app/root/pcm4-projection/autostart)
    attempt=0
    while [ -d state/worker.lock ] || ! automatic_idle; do
        attempt=$((attempt+1))
        [ "$attempt" -le 10 ] || { echo 'Worker did not stop. Files NOT restored; retain logs and restart PCM manually.';return 2; }
        sleep 1
    done
}
case "${1-}" in
  stage0) idle; sh controlled/run-mock-tests.sh ;;
  baseline-nav|baseline-other|baseline-carplay)
    idle
    [ ! -e /mnt/app/root/pcm4-projection/enabled ] || { echo 'Disable integration and restart PCM before stock baseline'; exit 2; }
    sh controlled/collect.sh "$PWD/logs/$("$PWD/pcm4tools.exe" stamp)-$$-$1-collection" ;;
  stage2)
    reviewed
    integration/pcm4-verify /armle/lib/libnvss_video.so 58d19e127e77b0973149fe83d7c44fd973fd76ab57fb99108c9e76d3f73f5430
    launch pattern ;;
  preflight)
    idle; reviewed
    sh controlled/ports.sh ports-require-free
    sh integration/install.sh --check ;;
  backup)
    idle;mkdir -p backups
    destination="$PWD/backups/baseline-$("$PWD/pcm4tools.exe" stamp)-$$"
    sh integration/install.sh --backup "$destination"
    echo "$destination" > state/baseline-path
    echo 'Pre-install application backup verified on SD; copy it to the computer.' ;;
  backup-export) backup=$(get_backup);export_backup "$backup" ;;
  backup-verify)
    if [ -f state/export-path ]; then backup=$(cat state/export-path)
    elif [ -f state/baseline-path ]; then backup=$(cat state/baseline-path)
    else backup=$(get_backup);fi
    sh integration/install.sh --verify-backup "$backup" ;;
  install)
    idle; reviewed
    [ ! -e state/backup-path ] || { echo 'Installation recorded; preserve/restore first'; exit 2; }
    [ ! -e state/pending-backup-path ] || { echo 'Interrupted installation receipt; inspect/restore first'; exit 2; }
    backup=/mnt/app/root/pcm4-backup-$("$PWD/pcm4tools.exe" stamp)-$$
    echo "$backup" > state/pending-backup-path
    if write_app --install "$backup"; then
        mv state/pending-backup-path state/backup-path
    else
        result=$?
        if [ ! -e "$backup" ]; then rm -f state/pending-backup-path;fi
        echo 'Installation did not finish cleanly; inspect logs and any retained pending recovery receipt.'
        exit "$result"
    fi
    export_backup "$backup"
    echo 'Installed DISABLED. Copy backup to computer, probe, then restart manually.' ;;
  probe)
    idle
    # Match the factory lsd.sh J9 loader paths. GEM's native-test environment
    # deliberately has no JRE directory; the installed control script inherits
    # this corrected environment without changing any installed/recovery file.
    (export JAVA_HOME=/ifs/jre
     export LD_LIBRARY_PATH="$JAVA_HOME/bin:/mnt/app/eso/hmi/graphics:/mnt/app/eso/hmi/lsd:${LD_LIBRARY_PATH-}"
     echo "J9 probe JAVA_HOME=$JAVA_HOME"
     echo "J9 probe LD_LIBRARY_PATH=$LD_LIBRARY_PATH"
     sh "$control" probe) ;;
  enable)
    idle; reviewed; [ -f state/backup-path ]
    (mount -uw /mnt/app; trap 'readonly_app || exit 2' EXIT; sh "$control" enable)
    echo 'Disconnect phone and restart manually; then select Start Stage4 renderer.' ;;
  stage4)
    verify_installed
    reviewed; [ -f /mnt/app/root/pcm4-projection/enabled ]
    [ ! -f /mnt/app/root/pcm4-projection/autostart ] || { echo 'Disable automatic mode and restart first'; exit 2; }
    sh "$PWD/pattern-context.sh" --check-integrated
    launch renderer ;;
  stage5-enable)
    idle; reviewed; [ -f stage4-reviewed ] || { echo 'Stage4 on-car review required before automatic mode'; exit 2; }
    verify_installed
    sh "$PWD/pattern-context.sh" --check-integrated
    (mount -uw /mnt/app; trap 'readonly_app || exit 2' EXIT; sh "$control" auto-enable) ;;
  stage5-disable)
    (mount -uw /mnt/app; trap 'readonly_app || exit 2' EXIT; sh "$control" auto-disable) ;;
  cluster-map|cluster-card|cluster-instruction|cluster-speed-on|cluster-speed-off|cluster-eta-on|cluster-eta-off|cluster-turn-left|cluster-turn-top|cluster-turn-right|cluster-turn-auto)
    reviewed; verify_installed
    # Explicit live config action is allowed while either renderer is running.
    (mount -uw /mnt/app; trap 'readonly_app || exit 2' EXIT; sh "$control" "$1") ;;
  collect-enabled)
    out="$PWD/logs/$("$PWD/pcm4tools.exe" stamp)-$$-enabled-collection"
    # Save current health before slow library/performance capture.
    early="$out-early-health"
    sh controlled/health.sh "$early"
    sh controlled/collect.sh "$out"
    mv "$early" "$out/health-early"
    if sh controlled/performance.sh "$out/performance"; then
        echo 'Performance and finite resource samples saved; use recorded timings.'
    else echo 'Performance capture incomplete; inspect performance/status.txt'; fi
    sh controlled/health.sh "$out/health-late"
    # A launch receipt/SD lock does not prove a live renderer. Preserve native
    # process/mapping evidence without signalling or changing any service.
    if pidin ar > "$out/processes.txt" 2>&1; then
        echo 'processes exit=0' > "$out/runtime-diagnostics.txt"
    else echo 'processes FAILED' > "$out/runtime-diagnostics.txt"; fi
    for process in dio_manager pcm4-projection-runtime pcm4-supervisor j9; do
        if pidin -p "$process" mem > "$out/$process-mappings.txt" 2>&1; then
            echo "$process mappings exit=0" >> "$out/runtime-diagnostics.txt"
        else echo "$process mappings FAILED" >> "$out/runtime-diagnostics.txt"; fi
    done
    for item in /mnt/app/root/pcm4-projection/enabled /mnt/app/root/pcm4-projection/autostart /tmp/pcm4-cluster-disable /tmp/pcm4-cluster-ready /tmp/pcm4-renderer-stop /tmp/pcm4-renderer-supervisor.lock state/worker.lock state/stop; do
        if [ -e "$item" ]; then
            echo "PRESENT: $item"
            ls -ld "$item" || :
        else echo "ABSENT: $item"; fi
    done > "$out/runtime-state.txt" 2>&1
    [ ! -f state/worker.lock/pid ] || cat state/worker.lock/pid > "$out/saved-worker-pid.txt"
    while IFS='|' read -r source target mode expected original; do
        echo "$source -> $target"
        if integration/pcm4-verify "$target" "$expected"; then echo 'IDENTITY PASS';
        else echo 'IDENTITY FAILED'; fi
    done < integration/manifest > "$out/installed-identities.txt" 2>&1
    for trace in /tmp/pcm4-hook.log /tmp/pcm4-runtime.log /tmp/pcm4-hmi.log /tmp/pcm4-runtime-fault.txt /tmp/pcm4-supervisor-budget; do
        if [ -e "$trace" ]; then
            if cp "$trace" "$out/${trace##*/}"; then echo "TRACE copied: $trace" >> "$out/runtime-diagnostics.txt";
            else echo "TRACE FAILED: $trace" >> "$out/runtime-diagnostics.txt"; fi
        else echo "TRACE absent: $trace" >> "$out/runtime-diagnostics.txt"; fi
    done
    [ ! -e /tmp/pcm4-renderer-supervisor.log ] || cat /tmp/pcm4-renderer-supervisor.log > "$out/supervisor.txt"
    [ ! -e /tmp/pcm4-cluster-ready ] || cat /tmp/pcm4-cluster-ready > "$out/readiness.txt" ;;
  restore|restore-stage4|restore-stage5)
    backup=$(get_backup)
    sh integration/install.sh --check-restore "$backup"
    stop_for_restore
    write_app --restore "$backup"
    if [ -f state/backup-path ]; then mv state/backup-path "state/restored-$("$PWD/pcm4tools.exe" stamp)-$$";fi
    if [ -f state/pending-backup-path ]; then mv state/pending-backup-path "state/restored-pending-$("$PWD/pcm4tools.exe" stamp)-$$";fi
    echo 'Originals restored. Restart manually. Backup and evidence retained.' ;;
  *) echo 'Unknown action'; exit 2 ;;
esac
