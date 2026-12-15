#!/bin/sh
# Copy volatile trial evidence first, then exercise only scratch files.
set -eu
umask 077
card=${0%/*}
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
run=$prefix/ramdisk/var/run
ram=$run/pcm4-wireless
state=$prefix/mnt/persist/pcm4-wireless
root=$prefix/mnt/app/root/pcm4-wireless
verify=$card/pcm4-verify
. "$card/qnx-tools.sh"

logs=$card/../pcm4-tests/logs
name=wireless-evidence-$(card_stamp)-$$
out=$logs/$name
mkdir -p "$logs"
mkdir "$out" || { echo 'Cannot write evidence to SD1. Use Verify SD1 writes.'; exit 1; }
echo "SD1: pcm4-tests/logs/$name"

if [ -f "$ram/runtime.log" ] && [ ! -L "$ram/runtime.log" ]; then
    tail -n 160 "$ram/runtime.log" > "$out/runtime-tail.txt"
fi
if [ -f "$root/cn-firewall.sh" ] && ! saved_firewall_active; then
    for snapshot in filter.before filter.open filter.wired filter.readback filter.applied; do
        if [ -f "$ram/$snapshot" ] && [ ! -L "$ram/$snapshot" ]; then
            cp "$ram/$snapshot" "$out/$snapshot" || echo "Could not copy PF snapshot $snapshot."
        fi
    done
fi

presence() {
    directory=$1
    shift
    for name in "$@"; do
        if [ -e "$directory/$name" ]; then
            echo "$name present"
        else
            echo "$name absent"
        fi
    done
}

{
    uname -s
    if saved_firewall_active; then
        echo 'Firewall mode for this boot is saved profiles.'
    elif [ -f "$root/cn-firewall.sh" ]; then
        echo 'Staged firewall mode is temporary anchor.'
    else
        echo 'Wireless overlay absent.'
    fi
    presence "$state" trial.pending trial.consumed enabled resetting
    presence "$ram" decided active runtime-started firewall.saved filter.wired filter.applied
    if [ -S "$prefix/tmp/carplay_si_control.sock" ]; then
        echo 'Integrator control socket present.'
    else
        echo 'Integrator control socket absent.'
    fi
    if [ -r "$ram/runtime.pid" ]; then
        pid=
        IFS= read -r pid < "$ram/runtime.pid" || :
        case $pid in
            ''|0|1|*[!0-9]*) echo 'Runtime PID invalid.' ;;
            *) if kill -0 "$pid" 2>/dev/null; then
                   echo "Runtime PID $pid responds."
               else
                   echo "Runtime PID $pid is absent."
               fi ;;
        esac
    fi
    if [ -r "$ram/session.verified" ]; then
        session=
        IFS= read -r session < "$ram/session.verified" || :
        [ "$session" != 1 ] || echo 'Accepted CarPlay session receipt present.'
    fi
} > "$out/state.txt"

scratch=$run/.pcm4-wireless-probe.$$
if ! mkdir "$scratch"; then
    echo 'FAIL: could not create a scratch directory under /ramdisk/var/run.' > "$out/preflight.txt"
    cat "$out/preflight.txt"
    exit 1
fi
trap 'rm -rf "$scratch"' 0
trap 'exit 1' 1 2 15
if (
    echo 'PCM4 wireless scratch probe' > "$scratch/first" &&
    mv "$scratch/first" "$scratch/second" &&
    echo 'PCM4 wireless scratch probe' > "$scratch/first" &&
    mv -f "$scratch/first" "$scratch/second" &&
    cp "$scratch/second" "$scratch/copy" &&
    files_match "$scratch/second" "$scratch/copy"
); then
    echo 'PASS: SD1 logging, RAM directory and replacement, and file verification.' > "$out/preflight.txt"
else
    echo 'FAIL: RAM file creation, replacement, copy or comparison failed.' > "$out/preflight.txt"
    cat "$out/preflight.txt"
    exit 1
fi
cat "$out/preflight.txt"
