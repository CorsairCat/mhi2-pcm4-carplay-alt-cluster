#!/bin/sh
# Finite read-only capture. Missing files/processes remain diagnostic evidence.
set -eu
[ "$#" = 1 ] || exit 2
[ "$(uname -s)" = QNX ] || exit 2
case "$1" in /*) ;; *) exit 2 ;; esac
mkdir "$1"
out=$1
base=$(cd "$(dirname "$0")" && echo "$PWD")
"$base/bin/pcm4tools.exe" monotonic-ms > "$out/before-ms.txt"
for file in pcm4-source-health.txt pcm4-video-health.txt pcm4-runtime-health.txt pcm4-supervisor-health.txt pcm4-hmi-health.txt pcm4-runtime-fault.txt pcm4-supervisor-budget pcm4-cluster-ready pcm4-cluster-ready.next; do
    if [ -e "/tmp/$file" ]; then
        cp "/tmp/$file" "$out/$file" || echo "COPY FAILED $file" >> "$out/status.txt"
    else echo "ABSENT $file" >> "$out/status.txt";fi
done
pidin info > "$out/system-info.txt" 2>&1 || echo 'system info failed' >> "$out/status.txt"
"$base/bin/pcm4tools.exe" monotonic-ms > "$out/after-ms.txt"
