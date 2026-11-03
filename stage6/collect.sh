#!/bin/sh
# Finite evidence capture shared by the two current stages. Never stops services.
set -eu
here=$(CDPATH= cd "$(dirname "$0")" && pwd)
base=$(CDPATH= cd "$here/.." && pwd)
diag=$base/diagnostics
out=$base/logs/$("$base/pcm4tools.exe" stamp)-$$-enabled-collection
mkdir -p "$base/logs"
early=$out-early-health
result=0
sh "$diag/health.sh" "$early" || result=2
sh "$diag/collect.sh" "$out" || result=2
[ -d "$out" ] || { echo "Collection failed; early evidence: $early";exit 2; }
[ ! -d "$early" ] || mv "$early" "$out/health-early"
sh "$diag/performance.sh" "$out/performance" || result=2
sh "$diag/health.sh" "$out/health-late" || result=2
pidin ar > "$out/processes.txt" 2>&1 || result=2
for process in dio_manager pcm4-projection-runtime j9;do
    pidin -p "$process" mem > "$out/$process-mappings.txt" 2>&1 || :
done
for file in /tmp/pcm4-hook.log /tmp/pcm4-runtime.log /tmp/pcm4-hmi.log /tmp/pcm4-runtime-fault.txt /tmp/pcm4-supervisor-budget /tmp/pcm4-renderer-supervisor.log /tmp/pcm4-cluster-ready /tmp/pcm4-cluster-ready.next /tmp/pcm4-stage7-health /tmp/pcm4-db-health /tmp/pcm4-db-response;do
    [ ! -f "$file" ] || cp "$file" "$out/${file##*/}"
done
app=/mnt/app/root/pcm4-projection
if [ -f "$app/complete-install" ];then
    mode=$(cat "$app/complete-install")
    case "$mode" in stage6|stage7)
        while IFS='|' read -r source target permission expected original;do
            echo "$source -> $target"
            if "$base/integration/pcm4-verify" "$target" "$expected";then echo 'IDENTITY PASS';else echo 'IDENTITY FAILED';fi
        done < "$base/$mode/full/manifest" > "$out/installed-identities.txt" 2>&1 ;;
    esac
fi
echo "Saved diagnostics: $out (exit=$result)"
exit "$result"
