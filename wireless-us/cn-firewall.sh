#!/bin/sh
# The only contents this runtime owns are in its named PF anchor.
set -eu
umask 077
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
root=$prefix/mnt/app/root/pcm4-wireless
ram=$prefix/ramdisk/var/run/pcm4-wireless
state=$prefix/mnt/persist/pcm4-wireless
pf=$prefix/mnt/app/armle/sbin/pfctl
[ -x "$pf" ] || pf=$prefix/armle/sbin/pfctl
anchor=PCM4WirelessCarPlay
receipt=$ram/filter.applied
verify=$root/pcm4-verify
. "$root/qnx-tools.sh"
if [ -f "$root/cn-firewall-saved.sh" ] && saved_firewall_active; then
    exec sh "$root/cn-firewall-saved.sh" "$@"
fi
raw=$ram/filter.raw.$$
trap 'rm -f "$raw" "$ram/filter.check.$$" "$ram/filter.re-anchor.$$"' 0

pf_step() {
    step=$1
    shift
    status=0
    "$pf" "$@" || status=$?
    if [ "$status" != 0 ]; then
        echo "CN PF $step failed (exit=$status)." >&2
    fi
    return "$status"
}

root_profile() {
    pf_step root-readback -sr > "$raw" || return $?
    if ! awk -v mode=strip -f "$root/cn-firewall.awk" "$raw"; then
        echo 'CN PF root readback failed anchor or stock safeguard validation.' >&2
        return 1
    fi
}

clear_rules() {
    rm -f "$receipt" || return 1
    pf_step anchor-clear -a "$anchor" -R -f /dev/null
}

check_baseline() {
    if ! files_match "$1" "$2"; then
        echo 'CN PF root rules changed from the verified baseline.' >&2
        return 1
    fi
}

prepare_anchor() {
    # Rebuild from the live root on every attempt. Install an empty anchor
    # before publishing its reference so a failed preflight opens no ports.
    # Preserve trailing newlines through command substitution for the exact
    # comparison with the live PF rules before commit.
    captured=$(pf_step prepare-root-readback -sr </dev/null && echo x) || return 1
    captured=${captured%x}
    echo "CN PF boot stdout length=${#captured}."
    if ! awk 'BEGIN {ORS=""} NR > 1 {print "\n"} {print}' > "$ram/filter.wired" <<EOF
$captured
EOF
    then
        echo 'CN PF could not save the boot readback.' >&2
        return 1
    fi
    saved=$(cat "$ram/filter.wired" && echo x) || return 1
    if [ "${saved%x}" != "$captured" ]; then
        echo 'CN PF saved boot readback differs from command output.' >&2
        return 1
    fi
    [ -n "$captured" ] || return 76
    if ! awk -v mode=attach -f "$root/cn-firewall.awk" "$ram/filter.wired" > "$ram/filter.with-anchor"; then
        echo 'CN PF prepare root failed stock safeguard validation.' >&2
        return 1
    fi
    pf_step prepare-syntax -n -R -f "$ram/filter.with-anchor" || return 1
    clear_rules || return 1
    pf_step prepare-root-before-load -sr > "$ram/filter.before" || return 1
    check_baseline "$ram/filter.before" "$ram/filter.wired" || return 1
    [ ! -d "$ram/commit" ] && [ ! -f "$state/resetting" ] || return 1
    if ! diagnostic=$("$pf" -R -f "$ram/filter.with-anchor" 2>&1); then
        echo "$diagnostic" >&2
        case "$diagnostic" in
            *'DIOCXCOMMIT: Resource busy'*) return 75 ;;
        esac
        echo 'CN PF prepare-root-load failed.' >&2
        return 1
    fi
    root_profile > "$ram/filter.readback" || return 1
    check_baseline "$ram/filter.readback" "$ram/filter.wired"
}

open_baseline() {
    [ -s "$ram/filter.wired" ] || {
        echo 'CN PF prepared baseline is missing.' >&2
        return 1
    }
    pf_step open-root-readback -sr > "$ram/filter.open"
    if awk -v mode=strip -f "$root/cn-firewall.awk" "$ram/filter.open" > "$ram/filter.readback"; then
        check_baseline "$ram/filter.readback" "$ram/filter.wired"
        return $?
    fi
    # The WLAN startup can replace the prepared root filter. Attach only to
    # a fully validated root with the stock safeguards and no CarPlay anchor.
    candidate=$ram/filter.re-anchor.$$
    if ! awk -v mode=attach -f "$root/cn-firewall.awk" "$ram/filter.open" > "$candidate"; then
        echo 'CN PF open root is unsafe for anchor reattachment.' >&2
        return 1
    fi
    echo 'CN PF anchor missing at open. Reattaching to the validated live root.'
    pf_step reattach-syntax -n -R -f "$candidate"
    clear_rules
    pf_step reattach-root-before-load -sr > "$raw"
    check_baseline "$raw" "$ram/filter.open"
    pf_step reattach-root-load -R -f "$candidate"
    root_profile > "$ram/filter.readback"
    check_baseline "$ram/filter.readback" "$ram/filter.open"
    cp "$ram/filter.readback" "$raw"
    mv -f "$raw" "$ram/filter.wired"
    echo 'CN PF anchor reattached and verified.'
}

case ${1:-} in
    prepare)
        for attempt in 1 2 3; do
            [ ! -d "$ram/commit" ] && [ ! -f "$state/resetting" ] || exit 1
            result=0
            prepare_anchor || result=$?
            [ "$result" != 0 ] || exit 0
            case "$result" in
                75) reason='root commit busy' ;;
                76) reason='root readback empty' ;;
                *) exit "$result" ;;
            esac
            if [ "$attempt" = 3 ]; then
                echo "CN PF prepare $reason after 3 attempts. Selecting wired." >&2
                exit 1
            fi
            echo "CN PF prepare $reason on attempt $attempt. Retrying with fresh readback." >&2
            sleep 1
        done
        ;;
    open)
        # Arm cleanup in the calling runtime before invoking this action.
        open_baseline
        pf_step anchor-syntax -n -a "$anchor" -R -f "$root/cn-firewall.rules"
        pf_step anchor-load -a "$anchor" -R -f "$root/cn-firewall.rules"
        pf_step anchor-readback -a "$anchor" -sr > "$receipt.new"
        if ! awk '
            /label "PCM4 wireless TCP"$/ {tcp++; next}
            /label "PCM4 wireless UDP"$/ {udp++; next}
            /label "PCM4 wireless mDNS"$/ {mdns++; next}
            {unexpected++}
            END {exit !(tcp && udp && mdns == 1 && !unexpected)}
        ' "$receipt.new"; then
            echo 'CN PF anchor readback failed rule label validation.' >&2
            exit 1
        fi
        root_profile > "$ram/filter.readback"
        check_baseline "$ram/filter.readback" "$ram/filter.wired"
        mv -f "$receipt.new" "$receipt"
        echo 'CN PF anchor loaded and verified.'
        ;;
    check)
        [ -s "$receipt" ]
        root_profile > "$ram/filter.check.$$"
        check_baseline "$ram/filter.check.$$" "$ram/filter.wired"
        pf_step anchor-check-readback -a "$anchor" -sr > "$ram/filter.check.$$"
        if ! files_match "$ram/filter.check.$$" "$receipt"; then
            echo 'CN PF anchor rules changed after open.' >&2
            exit 1
        fi
        ;;
    close)
        rm -f "$receipt.new"
        clear_rules
        ;;
    *) exit 2 ;;
esac
