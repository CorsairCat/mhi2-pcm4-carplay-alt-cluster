#!/bin/sh
# Read-only PF verification for saved wireless runtime and GEM Install.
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
if [ "$mode" = snapshot ]; then
    work=${ram%/*}/.pcm4-pf-readback.$$
fi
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
    timed_out=0
    [ "$mode" = monitor ] || echo "Reading PF $name rules."
    case "$name" in
        root) "$pf" -sr </dev/null > "$work/root" 2> "$work/errors" & ;;
        anchor) "$pf" -a PCM4WirelessCarPlay -sr </dev/null > "$work/anchor" 2> "$work/errors" & ;;
        *) return 2 ;;
    esac
    reader=$!
    second=0
    while [ "$second" -lt "$limit" ] && kill -0 "$reader" 2>/dev/null; do
        sleep 1
        second=$((second + 1))
        # Shows in Install status that the script is alive while pfctl waits.
        [ "$mode" = monitor ] || ! kill -0 "$reader" 2>/dev/null ||
            echo "Still waiting for pfctl ($name, ${second} s)."
    done
    if kill -0 "$reader" 2>/dev/null; then
        echo "PF $name readback timed out after $limit seconds." >&2
        # Thread states only (no arguments): who pfctl is blocked on.
        [ "$mode" = monitor ] || pidin -P pfctl 2>&1 | sed -n '1,8p' >&2 || :
        timed_out=1
        kill -KILL "$reader" 2>/dev/null || :
        # A pfctl blocked inside a /dev/pf ioctl may not die at once; a plain
        # wait would then hang Install for good. Wait at most 3 s, else leave it.
        gone=0
        while [ "$gone" -lt 3 ] && kill -0 "$reader" 2>/dev/null; do
            sleep 1
            gone=$((gone + 1))
        done
        if kill -0 "$reader" 2>/dev/null; then
            echo "PF $name reader did not exit after KILL; left behind." >&2
        else
            wait "$reader" 2>/dev/null || :
        fi
        reader=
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

# Save the exact output before the validation or cleanup touches it.
capture_readback() {
    capture_kind=$1
    capture_path=$2
    capture_status=0
    read_rules "$capture_kind" || capture_status=$?
    cp "$work/$capture_kind" "$capture_path" || echo "Could not save PF stdout to $capture_path." >&2
    cp "$work/errors" "$capture_path.stderr" || echo "Could not save PF stderr to $capture_path.stderr." >&2
    {
        echo "pfctl=$pf"
        case "$capture_kind" in
            root) echo 'args=-sr' ;;
            anchor) echo 'args=-a PCM4WirelessCarPlay -sr' ;;
        esac
        echo "status=$capture_status"
        if [ "$timed_out" = 1 ]; then echo "timeout_seconds=$limit"; fi
    } > "$capture_path.status" || echo "Could not save PF status to $capture_path.status." >&2
    return "$capture_status"
}

# A failed or empty query provides no live rule evidence. Keep its status
# distinct from a successful query that shows a conflicting ruleset.
require_rules() {
    if [ "$mode" = prepare ]; then
        boot_attempt=${2:-first}
        case "$boot_attempt" in first|retry) ;; *) return 2 ;; esac
        capture_readback "$1" "$ram/filter.boot.$boot_attempt" || return 75
    elif [ "$mode" = open ] && [ -f "$root/pcm4ac-native-pf-order" ]; then
        capture_readback "$1" "$ram/filter.boot.open-$1" || return 75
    else
        read_rules "$1" || return 75
    fi
    if [ ! -s "$work/$1" ]; then
        echo "PF $1 readback is empty." >&2
        return 75
    fi
}

case "$mode" in
    check) [ -s "$ram/filter.applied" ] ;;
    prepare|open|monitor) saved_firewall_active ;;
    snapshot)
        root_status=0
        anchor_status=0
        capture_readback root "$2" || root_status=$?
        capture_readback anchor "$2.anchor" || anchor_status=$?
        [ "$root_status" = 0 ] || exit "$root_status"
        if [ ! -s "$work/root" ]; then
            echo 'GEM-time PF root readback is empty.'
        elif awk -v mode=attach -f "${0%/*}/pcm4ac-firewall.awk" "$work/root" >/dev/null; then
            echo 'GEM-time PF root contains the expected stock safeguards.'
        elif awk -v mode=strip -f "${0%/*}/pcm4ac-firewall.awk" "$work/root" >/dev/null; then
            echo 'GEM-time PF root contains the expected safeguards and CarPlay anchor.'
        else
            echo 'GEM-time PF root is nonempty and differs from the expected rule layout.'
        fi
        exit "$anchor_status"
        ;;
    *) exit 2 ;;
esac
require_rules root "${2:-first}"
awk -v mode=strip -f "$root/pcm4ac-firewall.awk" "$work/root" > "$work/normalized" || {
    echo 'Could not verify the CarPlay anchor attachment in the PF root rules.' >&2
    if [ "$mode" = prepare ] &&
        awk -v mode=attach -f "$root/pcm4ac-firewall.awk" "$work/root" >/dev/null; then
        exit 76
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
require_rules anchor
if [ "$mode" = open ] || { [ "$mode" = monitor ] && [ ! -s "$ram/filter.applied" ]; }; then
    awk '
        /^pass in quick on uap0 inet proto tcp .* label "PCM4 wireless TCP"$/ {tcp++; next}
        /^pass in quick on uap0 inet proto udp .* label "PCM4 wireless UDP"$/ {udp++; next}
        /^pass in quick on uap0 inet proto udp .* label "PCM4 wireless mDNS"$/ {mdns++; next}
        {unexpected++}
        END {exit !(tcp && udp && mdns == 1 && !unexpected)}
    ' "$work/anchor" || {
        echo 'The saved CarPlay anchor has unexpected rules.' >&2
        exit 1
    }
    mv -f "$work/anchor" "$ram/filter.applied"
    exit 0
fi
files_match "$work/anchor" "$ram/filter.applied" || {
    echo 'PF CarPlay anchor rules changed during the trial.' >&2
    exit 1
}
