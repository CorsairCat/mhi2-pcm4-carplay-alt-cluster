#!/bin/sh
# Bounded manual diagnostic. Persistent integration uses the Java bridge instead.
set -eu
[ "$(uname -s)" = QNX ] || exit 2
[ -f stage2-reviewed ] || exit 2
mode=${1-}
case "$mode" in ''|--check-integrated) ;; *) exit 2 ;; esac
capture="$PWD/controlled/bin/diag-stdio.so"
prefix="$PWD/logs/$("$PWD/pcm4tools.exe" stamp)-$$-pattern-context"
out=$prefix
attempt=0
while ! mkdir "$out" 2>/dev/null; do
    [ -e "$out" ] || { echo "Cannot create context evidence: $out"; exit 2; }
    attempt=$((attempt+1))
    [ "$attempt" -le 100 ] || { echo 'Context evidence name attempts exhausted'; exit 2; }
    out="$prefix-$attempt"
done
echo "Context evidence: $out"
dm() {
    label=$1; shift
    if LD_PRELOAD="$capture" /eso/bin/apps/dmdt "$@" > "$out/$label.txt" 2> "$out/$label-stderr.txt"; then
        echo "$label exit=0" >> "$out/commands.txt"
    else
        result=$?
        echo "$label exit=$result" >> "$out/commands.txt"
        return 2
    fi
}
snapshot() {
    dm "$1" gs || return 2
    awk '
      $1 == "display" && $2 ~ /^[01]:$/ { d=$2; sub(":", "", d); seen[d]++; next }
      $1 == "terminal:" { terminal[d]=$2 }
      $1 == "size:" { w[d]=$2; h[d]=$4 }
      $1 == "context" && $2 == "id:" { context[d]=$3 }
      END {
        if (seen[0]!=1 || seen[1]!=1 || terminal[0]!="main" || terminal[1]!="2nd_lvds" ||
            w[0]!=800 || h[0]!=480 || w[1]!=448 || h[1]!=448 ||
            context[0]!~/^-?[0-9]+$/ || context[1]!~/^-?[0-9]+$/) exit 2;
        print context[0], context[1];
      }' "$out/$1.txt"
}
members() {
    awk '
      $1 == "displaymanager" && $2 == "knows" && $3 ~ /^[0-9]+$/ && $4 == "contexts:" { expected=$3; header++ }
      $2 == "|" { rows++; ids[$1]++; active=($1==900); if (active) count++; next }
      active && $1 ~ /^-?[0-9]+$/ && $2 ~ /^\(/ { list=list " " $1 }
      END {
        if (header!=1 || rows!=expected || count>1) exit 2;
        for (id in ids) if (ids[id]!=1) exit 2;
        if (!count) print "absent"; else print "members:" list;
      }
    ' "$1"
}
before=$(snapshot before) || { echo 'Cannot validate live topology'; exit 2; }
dm contexts-before gc
membership=$(members "$out/contexts-before.txt")
if [ "$mode" = --check-integrated ]; then
    [ "$membership" = 'members: 60' ] || {
        echo 'Integrated context900=[60] is missing or conflicting; renderer not started'; exit 2;
    }
    echo 'Integrated context900=[60] and cluster topology verified (read only)'
    exit 0
fi
[ ! -e /mnt/app/root/pcm4-projection/enabled ] || {
    echo 'Disable integration and restart PCM before this stock-context test'; exit 2;
}
set -- $before
main=$1; stock=$2
case "$stock" in 72|73|74|75|76|77) ;; *) echo 'Select the stock cluster navigation page first'; exit 2 ;; esac
case "$membership" in
    absent) ;;
    'members: 60')
        # Only reuse a context declared by an earlier run of this diagnostic.
        [ -f state/pattern-context-declared ] || { echo 'Context900 already exists without our receipt'; exit 2; } ;;
    *) echo 'Context900 collision; nothing switched'; exit 2 ;;
esac
dm displayables-before gd
producer=$(awk '
  $1=="displaymanager" && $2=="knows" && $3~/^[0-9]+$/ && $4=="displayables:" { expected=$3; header++ }
  $1~/^[0-9]+$/ && NF>=2 { rows++; if ($1==60) found=1 }
  END { if (header!=1 || rows!=expected) exit 2; print found ? "occupied" : "free" }
' "$out/displayables-before.txt")
if [ "$producer" = occupied ]; then
    echo 'Displayable60 already has a producer; nothing switched'; exit 2
fi
if [ "$membership" = absent ]; then
    dm declare dc 900 60
    dm contexts-declared gc
    [ "$(members "$out/contexts-declared.txt")" = 'members: 60' ] || {
        echo 'Context declaration did not read back as 900=[60]'; exit 2;
    }
    echo 'Diagnostic declared 900=[60]; no delete command is available. Recheck before every use.' > state/pattern-context-declared
fi
# Recheck immediately before takeover. This diagnostic is not an HMI policy hook.
current=$(snapshot before-select)
[ "$current" = "$before" ] || { echo 'Stock context changed; nothing switched'; exit 2; }
child=
watchdog=
restore() {
    current=$(snapshot "$1-before") || return 2
    set -- $current "$1"
    restoration_status=0
    [ "$1" = "$main" ] || { echo 'Main display context changed during test'; restoration_status=2; }
    if [ "$2" = 900 ]; then
        # gs prints vector index1; Porsche terminal1 controls internal display4.
        dm "$3-restore" sc 4 "$stock" || return 2
        after=$(snapshot "$3-after") || return 2
        [ "$after" = "$before" ] || { echo 'Stock restoration did not read back'; return 2; }
        echo "Restored cluster context $stock; main context $main unchanged"
    else
        echo "Cluster now has context $2; preserving it without another switch"
    fi
    return "$restoration_status"
}
cleanup() {
    result=$?
    trap '' EXIT HUP INT TERM
    : > "$out/watchdog-cancel"
    if [ -n "$child" ]; then
        kill -TERM "$child" 2>/dev/null || :
        # Restoration does not wait for a possibly blocked vendor call.
    fi
    if [ -n "$watchdog" ]; then wait "$watchdog" || result=2; fi
    restore cleanup || result=2
    if [ -n "$child" ]; then wait "$child" || :; fi
    [ ! -e "$out/watchdog-fired" ] || result=2
    echo "Pattern/context test exit=$result evidence=$out" > state/last-pattern-result
    cat state/last-pattern-result
    exit "$result"
}
trap cleanup EXIT
trap 'exit 130' INT TERM
(
    trap '' EXIT
    trap '' HUP
    count=0
    while [ "$count" -lt 10 ]; do
        sleep 1
        [ ! -e "$out/watchdog-cancel" ] || exit 0
        count=$((count+1))
    done
    : > "$out/watchdog-fired"
    echo 'Ten-second context watchdog fired; requesting stock restoration'
    restore watchdog
) > "$out/watchdog.txt" 2>&1 &
watchdog=$!
dm select sc 4 900
selected=$(snapshot selected)
[ "$selected" = "$main 900" ] || { echo 'Cluster context900 was not selected'; exit 2; }
echo "Selected cluster context900=[60]; main context $main unchanged"
controlled/bin/pcm4-render-test --mapping-and-identity-reviewed /armle/lib/libnvss_video.so controlled/media/pattern.pc4t 0 60 100 448 448 0 0 448 448 &
child=$!
set +e
wait "$child"
result=$?
set -e
child=
exit "$result"
