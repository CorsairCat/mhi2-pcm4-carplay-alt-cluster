#!/bin/sh
# Keep the hotspot exceptions tied to the lifetime of this daemon.
set -eu
umask 077
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
root=$prefix/mnt/app/root/pcm4-wireless
ram=$prefix/ramdisk/var/run/pcm4-wireless
state=$prefix/mnt/persist/pcm4-wireless
export H="$root"
export CP_ENV_FILE="$state/unit.env"
export CARPLAY_SI_POLICY_PATH="$state/wireless_policy.conf"
export CP_WIRELESS_LOG=-
if [ -f "$root/cn-pairing-retry" ]; then
    export CP_SETTINGS_DISABLED=1
fi
export LD_LIBRARY_PATH=/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
export IPL_CONFIG_DIR="${IPL_CONFIG_DIR:-/etc/eso/production}"
export IPL_CONFIG_DIR_DIO_MANAGER="${IPL_CONFIG_DIR_DIO_MANAGER:-$IPL_CONFIG_DIR}"
export CP_SI_CONTROL="${CP_SI_CONTROL:-/tmp/carplay_si_control.sock}"
unset LD_PRELOAD 2>/dev/null || :

running() { [ -f "$ram/active" ] && [ ! -f "$state/resetting" ]; }
running || exit 0
child=
identity_dir=
clear=0
finish() {
    status=$?
    trap - 0
    if [ "$clear" = 1 ] && ! sh "$root/cn-firewall.sh" close; then
        echo 'Could not clear the CarPlay PF anchor. Restart PCM.'
        status=78
    fi
    if [ -n "$child" ]; then
        kill -TERM "$child" 2>/dev/null || true
        wait "$child" 2>/dev/null || true
    fi
    rm -f "$ram/session.verified" "$ram/session.media" "$ram"/session.*.new
    if [ -n "$identity_dir" ]; then
        rm -rf "$identity_dir" || status=78
    fi
    rm -f "$ram/runtime.pid"
    exit "$status"
}
trap finish 0
trap 'exit 1' 1 2 15
echo "$$" > "$ram/runtime.pid"
rm -f "$ram/session.verified" "$ram/session.media" "$ram"/session.*.new
if [ -f "$root/cn-media-receipt" ]; then
    export CP_CN_RECEIPT_PATH="$ram/session.media"
    export CP_CN_RUNTIME_PID=$$
fi

while running; do
    result=0
    "$root/wireless_autoconf" --output "$CP_ENV_FILE" || result=$?
    case "$result" in
        0) break ;;
        75|76) sleep 3 ;;
        *) exit "$result" ;;
    esac
done
running || exit 0
[ -r "$CP_ENV_FILE" ] || exit 78
. "$CP_ENV_FILE"
[ -r "$IPL_CONFIG_DIR/framework.json" ] &&
    [ -r "$IPL_CONFIG_DIR_DIO_MANAGER/dio_manager.json" ] || {
    echo 'CN CarPlay factory framework or DIO configuration is unreadable.' >&2
    exit 78
}
case "$CP_SI_CONTROL" in /*) ;; *) exit 78 ;; esac
if config_check=$("$root/wireless-daemon" --check-config 2>&1); then
    [ -z "$config_check" ] || echo "$config_check"
    echo 'CN CarPlay factory accessory identity verified.'
else
    echo "$config_check" >&2
    case "$config_check" in
        *'missing/string required: iap2.accessoryIdentification.displayName'*|\
        *'missing/string required: iap2.accessoryIdentification.manufacturer'*|\
        *'missing/string required: iap2.accessoryIdentification.firmwareVersion'*) ;;
        *) exit 78 ;;
    esac
    mkdir "$ram/dio-config.$$" || exit 78
    identity_dir=$ram/dio-config.$$
    cat > "$identity_dir/dio_manager.json" <<'IDENTITY' || exit 78
{
  "iap2": {
    "accessoryIdentification": {
      "displayName": "Porsche PCM4",
      "manufacturer": "Porsche",
      "firmwareVersion": "MHI2_CN_POG11_K0816"
    }
  }
}
IDENTITY
    export IPL_CONFIG_DIR_DIO_MANAGER="$identity_dir"
    "$root/wireless-daemon" --check-config || exit 78
    echo 'CN CarPlay fallback accessory identity verified.'
fi
running || exit 0
clear=1
sh "$root/cn-firewall.sh" open
running || exit 0
"$root/wireless_runtime" "$root/wireless-daemon" &
child=$!
# Saved PF monitoring runs pfctl twice per check. Keep the 2 s liveness
# poll but verify the live rules every 10 s during a session.
ticks=0
while kill -0 "$child" 2>/dev/null && running; do
    sleep 2
    running || exit 0
    ticks=$((ticks + 1))
    [ "$ticks" -ge 5 ] || continue
    ticks=0
    sh "$root/cn-firewall.sh" check || exit 78
done
running || exit 0
result=0
wait "$child" || result=$?
child=
exit "$result"
