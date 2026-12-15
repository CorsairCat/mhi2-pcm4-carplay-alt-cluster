#!/bin/sh
# Read-only PF verification for the GEM Install action.
set -eu
umask 077
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
root=$prefix/mnt/app/root/pcm4-wireless
ram=$prefix/ramdisk/var/run/pcm4-wireless
verify=$root/pcm4-verify
. "${0%/*}/qnx-tools.sh"
pf=$prefix/mnt/app/armle/sbin/pfctl
[ -x "$pf" ] || pf=$prefix/armle/sbin/pfctl
mode=${1:-check}
limit=5
[ "$mode" != prepare ] || limit=3
work=$ram/install-readback.$$
mkdir "$work"
reader=
cleanup() {
    if [ -n "$reader" ]; then kill -KILL "$reader" 2>/dev/null || :; fi
    rm -rf "$work"
}
trap cleanup 0
trap 'exit 1' 1 2 15

read_rules() {
    name=$1
    shift
    echo "Reading PF $name rules."
    "$pf" "$@" -sr </dev/null > "$work/$name" 2> "$work/errors" &
    reader=$!
    second=0
    while [ "$second" -lt "$limit" ] && kill -0 "$reader" 2>/dev/null; do
        sleep 1
        second=$((second + 1))
    done
    if kill -0 "$reader" 2>/dev/null; then
        echo "PF $name readback timed out after $limit seconds." >&2
        return 124
    fi
    result=0
    wait "$reader" || result=$?
    reader=
    if [ "$result" != 0 ]; then
        cat "$work/errors" >&2
        echo "PF $name readback failed (exit $result)." >&2
        return "$result"
    fi
}

case "$mode" in
    check) [ -s "$ram/filter.applied" ] ;;
    prepare|open) saved_firewall_active ;;
    *) exit 2 ;;
esac
read_rules root
awk -v mode=strip -f "$root/cn-firewall.awk" "$work/root" > "$work/normalized" || {
    echo 'Could not verify the CarPlay anchor attachment in the PF root rules.' >&2
    if [ "$mode" = prepare ] && [ -f "$ram/firewall.saved" ] &&
        { [ ! -s "$work/root" ] || awk -v mode=attach -f "$root/cn-firewall.awk" "$work/root" >/dev/null; }; then
        exit 75
    fi
    exit 1
}
[ "$mode" != prepare ] || exit 0
if ! saved_firewall_active; then
    files_match "$work/normalized" "$ram/filter.wired" || {
        echo 'PF root rules changed since trial startup.' >&2
        exit 1
    }
fi
read_rules anchor -a PCM4WirelessCarPlay
if [ "$mode" = open ]; then
    awk '
        /^pass in quick on uap0 inet proto tcp .* label "PCM4 wireless TCP"$/ {tcp++; next}
        /^pass in quick on uap0 inet proto udp .* label "PCM4 wireless UDP"$/ {udp++; next}
        /^pass in quick on uap0 inet proto udp .* label "PCM4 wireless mDNS"$/ {mdns++; next}
        {unexpected++}
        END {exit !(tcp && udp && mdns == 1 && !unexpected)}
    ' "$work/anchor" || {
        echo 'The saved CarPlay anchor is empty or has unexpected rules.' >&2
        exit 1
    }
    mv -f "$work/anchor" "$ram/filter.applied"
    exit 0
fi
files_match "$work/anchor" "$ram/filter.applied" || {
    echo 'PF CarPlay anchor rules changed during the trial.' >&2
    exit 1
}
