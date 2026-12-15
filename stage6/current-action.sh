#!/bin/sh
# Active Stage6/7 release actions only; historical stage commands are not shipped.
set -eu
here=$(CDPATH= cd "$(dirname "$0")" && pwd)
base=$(CDPATH= cd "$here/.." && pwd)
prefix=${PCM4_STAGE6_ROOT-}
if [ "$(uname -s)" = QNX ];then
    [ -z "$prefix" ] && [ ! -f /usr/apps/MIBRoot ] || exit 2
else
    [ "${PCM4_STAGE6_TEST-}" = 1 ] && [ -n "$prefix" ] || exit 2
fi
app=$prefix/mnt/app/root/pcm4-projection
ram=$prefix/tmp/pcm4-db-
state=$base/state
verify=$base/integration/pcm4-verify
mkdir -p "$state"
fail(){ echo "$*" >&2;exit 2; }
verify_current(){
    [ -f "$app/complete-install" ] || fail 'Complete installation absent; use INSTALL ALL or REVERT ALL'
    mode=$(cat "$app/complete-install")
    case "$mode" in stage6|stage7) ;; *) fail 'Invalid installation receipt';;esac
    while IFS='|' read -r name target permission expected original;do
        "$verify" "$base/$mode/full/$name" "$expected" || fail "Payload differs: $name"
        "$verify" "$prefix$target" "$expected" || fail "Installed file differs: $name"
    done < "$base/$mode/full/manifest"
}
request() {
    action=$1;argument=${2-}
    [ -f "${ram}health" ] || fail 'Stage6 Java worker absent; restart PCM after installation'
    nonce=0
    [ ! -f "$state/stage6-nonce" ] || nonce=$(cat "$state/stage6-nonce")
    case "$nonce" in ''|*[!0-9]*) fail 'Invalid saved nonce' ;; esac
    [ "${#nonce}" -le 9 ] && [ "$nonce" -lt 999999999 ] || fail 'Request counter exhausted'
    nonce=$((nonce+1));echo "$nonce" > "$state/stage6-nonce"
    rm -f "${ram}response"
    { echo PCM4DBREQ1;echo "$nonce";echo "$action";echo "$argument";echo END1; } > "${ram}request"
    tries=0
    while [ "$tries" -lt 12 ]; do
        # Read each response once, then validate the complete framed content.
        response=$(cat "${ram}response" 2>/dev/null || :)
        header=$(echo "$response" | sed -n '1p');seen=$(echo "$response" | sed -n '2p')
        ending=$(echo "$response" | sed -n '5p');extra=$(echo "$response" | sed -n '6p')
        if [ "$header" = PCM4DBRESP1 ] && [ "$seen" = "$nonce" ] && [ "$ending" = END1 ] && [ -z "$extra" ]; then
            session=$(echo "$response" | sed -n '3p');answer=$(echo "$response" | sed -n '4p')
            case "$session" in ''|*[!0-9]*) fail 'Invalid worker session' ;; esac
            echo "$answer"
            case "$answer" in 'OK '*) return 0 ;; *) fail 'Database operation failed; inspect the response above' ;; esac
        fi
        sleep 1;tries=$((tries+1))
    done
    fail 'Database request timed out; no success assumed. Check Stage6 health/status before retrying.'
}
case "${1-}" in
  stage6-install-all|stage7-install-all|stage6-revert-stock|stage7-revert-stock|stage6-stop-all)
    exec /bin/sh "$here/complete.sh" "$1" ;;
  stage6-collect) exec /bin/sh "$here/collect.sh" ;;
  stage7-wireless-baseline) exec /bin/sh "$base/stage7/wireless-baseline.sh" "$verify" ;;
  stage6-safe-status|stage6-safe-default|stage6-safe-tall|stage6-safe-square|stage6-safe-custom)
    exec /bin/sh "$here/safe-area/action.sh" "$1" ;;
  stage6-input-status)
    echo 'Knob input advertisement experiment (applies on next CarPlay connection):'
    if [ -f "$app/cluster-knob" ];then cat "$app/cluster-knob";else echo 'off (passive baseline)';fi
    echo 'Requested ON uses features=2 and an independent OEM-generated knob descriptor.'
    echo 'Collected hook logs report cluster-input-advertised: a=2,b=1 means knob advertised; a=0,b=0 means passive.' ;;
  stage6-input-knob|stage6-input-passive)
    verify_current
    case "$1" in stage6-input-knob) value=on;;*) value=off;;esac
    pending=$app/cluster-knob.new-$$
    cleanup_input(){
        rm -f "$pending"
        if [ -z "$prefix" ];then sync && mount -ur /mnt/app || exit 2;fi
    }
    if [ -z "$prefix" ];then mount -uw /mnt/app || exit 2;fi
    trap cleanup_input EXIT
    echo "$value" > "$pending";chmod 644 "$pending";mv -f "$pending" "$app/cluster-knob"
    echo "Saved knob advertisement: $value. Disconnect and reconnect CarPlay to apply."
    echo 'ON advertises a knob on every connection; no HID registration or button events.' ;;
  stage6-status|stage7-status)
    verify_current
    echo "Complete installation: $mode"
    for name in enabled autostart stage6-db-enabled stage7-page-enabled safe-area.conf cluster-knob;do
        if [ -f "$app/$name" ];then echo "$name:";cat "$app/$name";else echo "ABSENT: $name";fi
    done
    for name in health response settings-a settings-b;do
        [ ! -f "$ram$name" ] || { echo "$name:";cat "$ram$name"; }
    done ;;
  stage7-page-result)
    [ -f "$prefix/tmp/pcm4-stage7-health" ] || fail 'No page receipt; restart PCM and open CAR vehicle settings first'
    cat "$prefix/tmp/pcm4-stage7-health" ;;
  stage6-db-status) verify_current;request status '' ;;
  stage6-override-on|stage6-override-off|stage6-cluster-card|stage6-cluster-map|stage6-cluster-instruction|stage6-cluster-speed-on|stage6-cluster-speed-off|stage6-cluster-eta-on|stage6-cluster-eta-off|stage6-cluster-turn-left|stage6-cluster-turn-top|stage6-cluster-turn-right|stage6-cluster-turn-auto)
    verify_current;request setting "${1#stage6-}"
    echo 'Saved through database service. Override changes apply after CarPlay reconnect; display options use live commands.' ;;
  *) fail 'Unknown current Stage6/7 action' ;;
esac
