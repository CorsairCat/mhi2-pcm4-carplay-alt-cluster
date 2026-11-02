#!/bin/sh
# Read-only QNX CPU observations, outside the renderer. No background monitor.
set -eu
[ "$#" = 1 ] || { echo 'usage: performance.sh /absolute/new-output-directory'; exit 2; }
[ "$(uname -s)" = QNX ] || { echo 'QNX required'; exit 2; }
case "$1" in /*) ;; *) exit 2 ;; esac
base=$(cd "$(dirname "$0")" && echo "$PWD")
helper=$base/bin/pcm4tools.exe
mkdir "$1"
out=$1
exec > "$out/status.txt" 2>&1
echo 'Five process CPU snapshots, at least two-second spacing; collection adds some observer load.'
echo 'Counters: PID|name|start time|user CPU seconds|kernel CPU seconds.'
echo 'CPU deltas include threads in each process, exclude child processes.'
echo 'GPU utilization: UNAVAILABLE (no verified MU1476 read-only hardware counter).'
echo 'NvSS decode wall time and graphics driver CPU are not GPU utilization.'
failed=0
pidin info > "$out/system-info.txt" 2>&1 || failed=1
for sample in 0 1 2 3 4; do
    [ "$sample" = 0 ] || sleep 2
    "$helper" monotonic-ms > "$out/$sample-before-ms.txt" || failed=1
    pidin -F '%a|%N|%t|%u|%v' > "$out/$sample-cpu.txt" 2> "$out/$sample-cpu-stderr.txt" || failed=1
    "$helper" monotonic-ms > "$out/$sample-after-ms.txt" || failed=1
    # Two finite resource samples; compare successive captures across the soak; queries add capture time.
    if [ "$sample" = 0 ] || [ "$sample" = 4 ]; then
        pidin info > "$out/$sample-system-info.txt" 2>&1 || failed=1
        for process in pcm4-projection-runtime pcm4-supervisor dio_manager j9 devg-nvrm; do
            for query in memory fds threads; do
                pidin -p "$process" "$query" > "$out/$sample-$process-$query.txt" 2>&1 || echo "resource-incomplete $sample $process $query"
            done
        done
    fi
done
# Preserve thread states for correlation, not as another CPU-percentage source.
for process in pcm4-projection-runtime dio_manager j9 devg-nvrm; do
    pidin -p "$process" ttimes > "$out/$process-threads.txt" 2>&1 || :
done
echo "capture-incomplete=$failed"
[ "$failed" = 0 ]
