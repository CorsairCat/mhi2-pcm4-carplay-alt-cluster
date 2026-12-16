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
    # Evidence leaves the car: redact phone and unit Bluetooth/Wi-Fi addresses.
    tail -n 320 "$ram/runtime.log" | awk '
        BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex }
        { gsub(mac, "<redacted>"); print }
    ' > "$out/runtime-tail.txt"
fi
if [ -r "$card/cn-crash-evidence.sh" ]; then
    sh "$card/cn-crash-evidence.sh" "$out" ||
        echo 'Could not complete native crash evidence collection.'
fi
if [ -f "$root/cn-pairing-retry" ] && command -v sloginfo >/dev/null 2>&1; then
    sloginfo -t 2>/dev/null | awk '
        /\[cp-graft\]/ {
            gsub(/peer=[0-9A-Fa-f:]+/, "peer=<redacted>")
            print
        }
    ' | tail -n 120 > "$out/bluetooth-graft.txt"
fi
if [ -f "$root/cn-hmi-callback" ]; then
    if [ -f "$prefix/tmp/pcm4-bt-callback.log" ] && [ ! -L "$prefix/tmp/pcm4-bt-callback.log" ]; then
        tail -n 120 "$prefix/tmp/pcm4-bt-callback.log" > "$out/bluetooth-callback.txt"
    fi
    # HMI side of wireless admission: DSI discovery/connection input,
    # TMDeviceControl states and CarPlayDSIManager.activate (no addresses).
    if [ -f "$prefix/tmp/pcm4-smi-callback.log" ] && [ ! -L "$prefix/tmp/pcm4-smi-callback.log" ]; then
        tail -n 400 "$prefix/tmp/pcm4-smi-callback.log" > "$out/hmi-smi.txt"
    fi
    if command -v sloginfo >/dev/null 2>&1; then
        sloginfo -t 2>/dev/null | awk '
            BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex }
            /TIMEOUT_STARTUP|CDIOManager|CControllerInternalEvent_WatchdogState/ ||
            /dio_manager/ && /exit|terminated|signal|fault|watchdog/ {
                gsub(mac, "<redacted>")
                print
            }
        ' | tail -n 120 > "$out/receiver-slog.txt"
    fi
fi
for snapshot in "$ram"/filter.boot.*; do
    if [ -f "$snapshot" ] && [ ! -L "$snapshot" ]; then
        cp "$snapshot" "$out/${snapshot##*/}" || echo "Could not copy PF boot snapshot $snapshot."
    fi
done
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
    if [ -f "$root/cn-native-pf-order" ]; then
        presence "$prefix/tmp" dhcp.opts
    fi
    if [ -f "$root/cn-pairing-retry" ]; then
        presence "$root" cn-pairing-retry
        presence "$prefix/tmp" carplay_bt_probe carplay_bt_wake
    fi
    if [ -f "$root/cn-hmi-callback" ]; then
        presence "$root" cn-hmi-callback
        presence "$prefix/tmp" pcm4-bt-callback.log pcm4-smi-callback.log
        installed=$prefix/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar
        if files_match "$installed" "$card/../pcm4-tests/stage6/full/pcm4-cluster-addon.jar" ||
            files_match "$installed" "$card/../pcm4-tests/stage7/full/pcm4-cluster-addon.jar"; then
            echo 'CN Bluetooth callback add-on installed.'
        else
            echo 'CN Bluetooth callback add-on differs from this SD card.'
        fi
        # Can the HMI JVM see the trial flag, and does add-on code run at all?
        ls -ld "$root" "$root/cn-hmi-callback" 2>&1 | awk '{ print "mode", $1, $3, $NF }'
        presence "$prefix/tmp" pcm4-hmi.log pcm4-hmi-health.txt pcm4-db-health
        if command -v pidin >/dev/null 2>&1; then
            pidin user 2>/dev/null | awk 'NR == 1 || /j9|lsd/' | head -n 4
        fi
    fi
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
    if [ -f "$card/cn-media-receipt" ]; then
        if [ -r "$ram/session.media" ]; then
            echo 'Current wireless media receipt (runtime daemon epoch generation session receiver PID):'
            cat "$ram/session.media" || :
        else
            echo 'Current wireless media receipt absent.'
        fi
    elif [ -r "$ram/session.verified" ]; then
        session=
        IFS= read -r session < "$ram/session.verified" || :
        [ "$session" != 1 ] || echo 'Accepted CarPlay session receipt present.'
    fi
} > "$out/state.txt"

if [ -f "$card/cn-firewall.awk" ]; then
    sh "$card/promotion-check.sh" snapshot "$out/filter.gem" > "$out/firewall-gem.txt" 2>&1 ||
        echo 'GEM-time PF readback failed. See firewall-gem.txt.'
fi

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
