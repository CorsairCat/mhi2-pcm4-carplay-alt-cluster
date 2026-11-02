#!/bin/sh
# Explicit future on-unit controls; no reboot or service killing.
set -eu
base=/mnt/app/root/pcm4-projection
case "${1-}" in
  cluster-map|cluster-card|cluster-instruction|cluster-speed-on|cluster-speed-off|cluster-eta-on|cluster-eta-off|cluster-turn-left|cluster-turn-top|cluster-turn-right|cluster-turn-auto)
    [ -f "$base/libpcm4-carplay.so" ] || { echo 'Integration payload missing.' >&2; exit 2; }
    case "$1" in
      cluster-map) setting=cluster-view; selected=map-only ;;
      cluster-instruction) setting=cluster-view; selected=card-only ;;
      cluster-card) setting=cluster-view; selected=map-card ;;
      cluster-speed-on) setting=speed-limit; selected=on ;;
      cluster-speed-off) setting=speed-limit; selected=off ;;
      cluster-eta-on) setting=arrival-info; selected=on ;;
      cluster-eta-off) setting=arrival-info; selected=off ;;
      cluster-turn-left) setting=turn-card-placement; selected=left ;;
      cluster-turn-top) setting=turn-card-placement; selected=top ;;
      cluster-turn-right) setting=turn-card-placement; selected=right ;;
      cluster-turn-auto) setting=turn-card-placement; selected=auto ;;
    esac
    # Mutable owner setting is intentionally outside the binary manifest.
    # Same-filesystem rename prevents a partial value reaching the hook.
    pending="$base/$setting.new-$$"
    trap 'rm -f "$pending"' EXIT
    echo "$selected" > "$pending"
    mv -f "$pending" "$base/$setting"
    echo "Saved $setting: $selected (persists after reboot)."
    echo 'Active hook reads this within 0.5s; queued commands finish before showUI + keyframe.'
    echo 'No renderer restart. Check the image; saving does not prove iPhone accepted the view.'
    ;;
  disable)
    : > /tmp/pcm4-cluster-disable
    : > /tmp/pcm4-renderer-stop
    rm -f "$base/enabled" "$base/autostart"
    echo 'Java release requested; hooks disabled for next process start. Restart MMI manually.'
    ;;
  enable)
    [ -f "$base/libpcm4-carplay.so" ] || { echo 'Integration payload missing.' >&2; exit 1; }
    rm -f /tmp/pcm4-cluster-disable
    : > "$base/enabled"
    echo 'Candidate enabled for next startup. Start renderer and restart MMI manually.'
    ;;
  auto-enable)
    [ -f "$base/enabled" ] && [ -f "$base/supervisor.sh" ] || { echo 'Enabled stage5 payload required.' >&2; exit 1; }
    rm -f /tmp/pcm4-renderer-stop /tmp/pcm4-cluster-disable
    : > "$base/autostart"
    echo 'Shell automatic renderer enabled for next PCM startup. Restart manually; verify progress and image after boot.'
    ;;
  auto-disable)
    : > /tmp/pcm4-renderer-stop
    : > /tmp/pcm4-cluster-disable
    rm -f "$base/autostart"
    echo 'Automatic renderer stop/release requested. Restart PCM manually; integration remains installed.'
    ;;
  renderer)
    export IPL_CONFIG_DIR=/etc/eso/production
    if [ -n "${2-}" ]; then
        exec "$base/pcm4-projection-runtime" --enable /armle/lib/libnvss_video.so --owner-pid "$2"
    fi
    exec "$base/pcm4-projection-runtime" --enable /armle/lib/libnvss_video.so
    ;;
  probe)
    # Native /ifs JXE remains the factory class source. The original startup
    # discovers our addon JAR before that image, matching its jars directory path.
    exec /ifs/jre/bin/j9 -jcl:foun11 \
      -Xbootclasspath:/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar:/ifs/lsd.jxe \
      local.pcm4.LoadProbe
    ;;
  *) echo "usage: $0 enable|disable|auto-enable|auto-disable|cluster-map|cluster-card|cluster-instruction|cluster-speed-on|cluster-speed-off|cluster-eta-on|cluster-eta-off|cluster-turn-left|cluster-turn-top|cluster-turn-right|cluster-turn-auto|renderer|probe" >&2; exit 2 ;;
esac
