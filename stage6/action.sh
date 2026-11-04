#!/bin/sh
# Invoked by the Stage6/7 GEM dispatcher on MMX. Stage5 files are retained on SD.
set -eu
here=$(CDPATH= cd "$(dirname "$0")" && pwd)
base=$(CDPATH= cd "$here/.." && pwd)
prefix=${PCM4_STAGE6_ROOT-}
if [ "$(uname -s)" = QNX ]; then
    [ -z "$prefix" ] && [ ! -f /usr/apps/MIBRoot ] || exit 2
else
    [ "${PCM4_STAGE6_TEST-}" = 1 ] && [ -n "$prefix" ] || { echo 'QNX MMX required'; exit 2; }
fi
app=$prefix/mnt/app/root/pcm4-projection
jar=$prefix/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar
hook=$app/libpcm4-carplay.so
ram=$prefix/tmp/pcm4-db-
verify=$base/integration/pcm4-verify
state=$base/state
mkdir -p "$state"
fail() { echo "$*" >&2; exit 2; }
digest() { "$verify" "$1"; }
payload() {
    seen='|';count=0
    while IFS='|' read -r name hash; do
        case "$name" in pcm4-cluster-addon-stage6.jar|libpcm4-carplay-stage6.so) ;; *) fail 'Invalid Stage6 payload manifest' ;; esac
        case "$seen" in *"|$name|"*) fail 'Duplicate Stage6 payload' ;; esac
        seen=$seen$name'|';count=$((count+1))
        "$verify" "$here/$name" "$hash" || fail "Stage6 payload differs: $name"
    done < "$here/payload.manifest"
    [ "$count" = 2 ] || fail 'Incomplete Stage6 payload manifest'
}
stage7_payload() {
    [ -f "$base/stage7/payload.manifest" ] || fail 'Stage7 payload absent'
    IFS='|' read -r name expected < "$base/stage7/payload.manifest"
    [ "$name" = pcm4-cluster-addon-stage7.jar ] || fail 'Invalid Stage7 payload manifest'
    "$verify" "$base/stage7/$name" "$expected" || fail 'Stage7 payload differs'
}
verify_current() {
    if [ -f "$app/complete-install" ]; then
        complete_mode=$(cat "$app/complete-install")
        case "$complete_mode" in stage6|stage7) ;; *) fail 'Invalid complete-install receipt';;esac
        while IFS='|' read -r name target mode expected original; do
            "$verify" "$base/$complete_mode/full/$name" "$expected" || fail "Complete payload differs: $name"
            "$verify" "$prefix$target" "$expected" || fail "Installed complete dependency differs: $name"
        done < "$base/$complete_mode/full/manifest"
        return
    fi
    payload
    while IFS='|' read -r name target mode expected original; do
        "$verify" "$base/integration/$name" "$expected" || fail "Stage5 recovery payload differs: $name"
        if "$verify" "$prefix$target" "$expected" 2>/dev/null; then :
        else
            case "$name" in
              pcm4-cluster-addon.jar) replacement=pcm4-cluster-addon-stage6.jar ;;
              libpcm4-carplay.so) replacement=libpcm4-carplay-stage6.so ;;
              *) fail "Installed Stage5 dependency differs: $name" ;;
            esac
            testhash=$(digest "$here/$replacement")
            if ! "$verify" "$prefix$target" "$testhash" 2>/dev/null; then
                if [ "$name" = libpcm4-carplay.so ]; then
                    # Exact previous Stage6 release, accepted for in-place upgrade/recovery.
                    "$verify" "$prefix$target" 46a12caa8b274889066ca612c94f6acb85d2168dcd1c308fc2dd2720bf7a2b59 || fail "Unknown installed binary: $name"
                    continue
                fi
                [ "$name" = pcm4-cluster-addon.jar ] || fail "Unknown installed binary: $name"
                stage7_payload
                "$verify" "$prefix$target" "$(digest "$base/stage7/pcm4-cluster-addon-stage7.jar")" || fail "Unknown installed binary: $name"
            fi
        fi
    done < "$base/integration/manifest"
}
quiet() {
    [ ! -e "$app/enabled" ] && [ ! -e "$app/autostart" ] || fail 'Use STOP/DISABLE, then restart PCM before changing binaries'
    if [ -z "$prefix" ]; then
        processes=$state/stage6-processes.txt
        pidin ar > "$processes" || fail 'Cannot query processes'
        while IFS= read -r line; do
            case "$line" in *pcm4-projection-runtime*|*pcm4-supervisor*|*pcm4-render-test*|*'/pcm4-projection/supervisor.sh'*) fail 'Renderer/supervisor still running; restart first' ;; esac
        done < "$processes"
    fi
}
readonly_app() {
    failed=0
    sync || failed=1
    mount -ur /mnt/app || failed=1
    [ "$failed" = 0 ] || { echo 'Application flush/read-only cleanup failed'; return 2; }
}
write_overlay() (
    pending=
    cleanup() {
        [ -z "$pending" ] || rm -f "$pending"
        if [ -z "$prefix" ]; then readonly_app || exit 2; fi
    }
    if [ -z "$prefix" ]; then mount -uw /mnt/app || exit 2; fi
    trap cleanup EXIT
    for item in $overlay_items; do
        case "$item" in
          jar) target=$jar; source=$jarsource; permission=644 ;;
          hook) target=$hook; source=$hooksource; permission=755 ;;
        esac
        expected=$(digest "$source")
        pending=$target.stage6-new-$$
        [ ! -e "$pending" ] || fail 'Staging path exists'
        cp "$source" "$pending";chmod "$permission" "$pending"
        "$verify" "$pending" "$expected"
        mv -f "$pending" "$target";pending=
        "$verify" "$target" "$expected"
    done
    if [ "$mode" = stage5 ]; then rm -f "$app/stage6-db-enabled"
    else
        pending=$app/stage6-db-enabled.new-$$
        echo "$mode" > "$pending";mv -f "$pending" "$app/stage6-db-enabled";pending=
    fi
    case "${page_mode-off}" in
      off) rm -f "$app/stage7-page-enabled" ;;
      test|add)
        pending=$app/stage7-page-enabled.new-$$
        echo "$page_mode" > "$pending";mv -f "$pending" "$app/stage7-page-enabled";pending= ;;
      *) fail 'Invalid page mode' ;;
    esac
)
require_mode() { [ -f "$app/stage6-db-enabled" ] && [ "$(cat "$app/stage6-db-enabled")" = "$1" ] || fail "Stage6 $1 installation/restart required"; }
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
  stage6-collect)
    exec /bin/sh "$base/controlled/collect.sh" "$base/logs/complete-$("$base/pcm4tools.exe" stamp)-$$-collection" ;;
  stage6-install-all|stage7-install-all|stage6-revert-stock|stage7-revert-stock|stage6-stop-all)
    exec /bin/sh "$here/complete.sh" "$1" ;;
  stage6-safe-status|stage6-safe-default|stage6-safe-tall|stage6-safe-square|stage6-safe-custom)
    exec /bin/sh "$here/safe-area/action.sh" "$1" ;;
  stage6-status|stage7-status)
    verify_current
    echo 'Stage6 mode:';if [ -f "$app/stage6-db-enabled" ]; then cat "$app/stage6-db-enabled";else echo inactive;fi
    echo 'Stage7 page mode:';if [ -f "$app/stage7-page-enabled" ]; then cat "$app/stage7-page-enabled";else echo inactive;fi
    for name in health response settings-a settings-b; do
        if [ -f "$ram$name" ]; then echo "$name:";cat "$ram$name";fi
    done ;;
  stage6-install-test|stage6-install-full|stage6-restore|stage7-install-test|stage7-install-add|stage7-restore-stage6)
    verify_current
    overlay_items='jar hook'
    # A DB-only test atop the exact Stage5 hook replaces just the JAR.
    # Rendering and startup flags remain untouched; the Java change takes
    # effect after reboot. Native replacement/downgrade still requires quiet.
    if [ "$1" = stage6-install-test ] && "$verify" "$hook" "$(digest "$base/integration/libpcm4-carplay.so")" 2>/dev/null; then
        overlay_items=jar
    else quiet
    fi
    jarsource=$here/pcm4-cluster-addon-stage6.jar
    hooksource=$base/integration/libpcm4-carplay.so
    mode=java-test
    case "$1" in
      stage6-install-full)
        mode=full;hooksource=$here/libpcm4-carplay-stage6.so ;;
      stage6-restore) mode=stage5;jarsource=$base/integration/pcm4-cluster-addon.jar ;;
      stage7-install-test)
        stage7_payload;page_mode=test;jarsource=$base/stage7/pcm4-cluster-addon-stage7.jar
        hooksource=$hook
        if [ -f "$app/stage6-db-enabled" ]; then mode=$(cat "$app/stage6-db-enabled");fi
        case "$mode" in java-test|full) ;; *) fail 'Unknown existing Stage6 mode' ;; esac ;;
      stage7-install-add)
        stage7_payload;page_mode=add;mode=full
        jarsource=$base/stage7/pcm4-cluster-addon-stage7.jar;hooksource=$here/libpcm4-carplay-stage6.so ;;
      stage7-restore-stage6) mode=full;hooksource=$here/libpcm4-carplay-stage6.so ;;
    esac
    echo "$mode" > "$state/stage6-pending"
    write_overlay
    mv -f "$state/stage6-pending" "$state/stage6-installed"
    echo "Installed $mode; Stage5 recovery files retained. Restart PCM manually."
    echo "Stage7 page mode: ${page_mode-off}"
    echo 'A separate J9 probe only checks linkage; it never accesses the vehicle database.' ;;
  stage6-probe|stage7-probe)
    verify_current
    probe_class=local.pcm4.Stage6Probe
    if [ "$1" = stage7-probe ]; then stage7_payload;probe_class=local.pcm4.Stage7Probe;fi
    export JAVA_HOME=/ifs/jre
    export LD_LIBRARY_PATH="$JAVA_HOME/bin:/mnt/app/eso/hmi/graphics:/mnt/app/eso/hmi/lsd:${LD_LIBRARY_PATH-}"
    exec /ifs/jre/bin/j9 -jcl:foun11 -Xbootclasspath:"$jar":/ifs/lsd.jxe "$probe_class" ;;
  stage7-page-result)
    if [ -f "$app/stage7-page-enabled" ]; then echo 'Page mode:';cat "$app/stage7-page-enabled";else echo 'Stage7 mode absent';fi
    [ -f "$prefix/tmp/pcm4-stage7-health" ] || fail 'No page receipt; restart PCM and open CAR vehicle settings first'
    cat "$prefix/tmp/pcm4-stage7-health" ;;
  stage6-db-status) verify_current;request status '' ;;
  stage6-probe-write)
    require_mode java-test;verify_current
    probe_nonce=0
    [ ! -f "$state/stage6-nonce" ] || probe_nonce=$(cat "$state/stage6-nonce")
    case "$probe_nonce" in ''|*[!0-9]*) fail 'Invalid saved probe counter' ;; esac
    [ "${#probe_nonce}" -le 9 ] || fail 'Invalid saved probe counter'
    probe=$((1614020608+(probe_nonce+1)%65536))
    request probe-write "$probe"
    { echo "$probe";echo "$session";echo "$(digest "$here/pcm4-cluster-addon-stage6.jar")"; } > "$state/stage6-probe-expected"
    rm -f "$state/stage6-db-reviewed"
    echo 'Now restart PCM manually; then select READ AFTER RESTART. Readback in this session does not prove durability.' ;;
  stage6-probe-read)
    require_mode java-test;verify_current
    [ -f "$state/stage6-probe-expected" ] || fail 'Run DB probe WRITE first'
    probe=$(sed -n '1p' "$state/stage6-probe-expected");previous=$(sed -n '2p' "$state/stage6-probe-expected");build=$(sed -n '3p' "$state/stage6-probe-expected")
    [ "$build" = "$(digest "$here/pcm4-cluster-addon-stage6.jar")" ] || fail 'Probe was written by a different addon build'
    request probe-read "$probe"
    [ "$session" != "$previous" ] || fail 'Same HMI session: restart PCM before checking persistence'
    echo "$build" > "$state/stage6-db-reviewed"
    echo 'PASS: probe value survived into a different HMI session. This does not establish abrupt-power-loss durability.' ;;
  stage6-migrate) require_mode full;verify_current;request migrate '' ;;
  stage6-override-on|stage6-override-off|stage6-cluster-card|stage6-cluster-map|stage6-cluster-instruction|stage6-cluster-speed-on|stage6-cluster-speed-off|stage6-cluster-eta-on|stage6-cluster-eta-off)
    require_mode full;verify_current;request setting "${1#stage6-}"
    echo 'Saved through the database service. Enable/disable applies after reconnecting CarPlay; layout changes use the existing live command path.' ;;
  stage6-enable-auto)
    verify_current
    current_mode=$(cat "$app/stage6-db-enabled")
    case "$current_mode" in
      java-test)
        "$verify" "$jar" "$(digest "$here/pcm4-cluster-addon-stage6.jar")"
        "$verify" "$hook" "$(digest "$base/integration/libpcm4-carplay.so")"
        echo 'Java DB test + unchanged Stage5 video hook. No full DB profile required.' ;;
      full)
        "$verify" "$hook" "$(digest "$here/libpcm4-carplay-stage6.so")"
        if ! "$verify" "$jar" "$(digest "$here/pcm4-cluster-addon-stage6.jar")" 2>/dev/null; then
            stage7_payload;"$verify" "$jar" "$(digest "$base/stage7/pcm4-cluster-addon-stage7.jar")"
        fi
        request status ''
        case "$answer" in *' full=true loaded=true') ;; *) fail 'Restart into full mode and migrate/load settings first' ;; esac ;;
      *) fail 'Stage6 java-test or full installation required' ;;
    esac
    (if [ -z "$prefix" ]; then mount -uw /mnt/app;trap 'readonly_app || exit 2' EXIT;fi
     sh "$app/control.sh" enable
     sh "$app/control.sh" auto-enable)
    echo 'Stage6 uses the existing Stage5 shell supervisor. Restart PCM manually; reconnect CarPlay after startup.' ;;
  *) fail 'Unknown Stage6 action' ;;
esac
