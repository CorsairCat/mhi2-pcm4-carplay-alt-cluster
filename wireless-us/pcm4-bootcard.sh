#!/bin/sh
# 0.6.5 boot-time SD card requests. boot.sh starts this once per boot, in the
# background, before anything else of ours; it never holds a stock service.
# 0.6.7: also installed with wired CarPlay / Alt Screen as
# /mnt/app/root/pcm4-bootcard/ (carplay.sh), started from the wired lsd.sh, so
# an Alt Screen only unit has it too. Whichever launcher creates the RAM gate
# first starts its copy; the other starts nothing. A copy restores and
# verifies with the files of its own folder.
#
# It watches the SD slots (slot 1 /fs/sda0, slot 2 /fs/sdb0) for a request
# file at the card root: every second for the first 20 s, then every 5 s until
# 600 s after it started (0.6.12: it used to give up after 20 s, and a card the
# unit mounted later, as on some cold boots, or one inserted after start-up,
# was ignored):
#   pcm4-restore.txt  renamed to pcm4-restore-done.txt first (a card that
#                     cannot be written is left alone and nothing is
#                     restored), 60 s later GEM Restore stock (carplay.sh restore:
#                     wireless, then wired files; on an Alt Screen only unit
#                     the wireless step finds nothing) runs from the files
#                     INSTALLED ON THE UNIT, on the running system as GEM's
#                     does; stock takes effect at the next restart. Result log
#                     on the card: pcm4ac-kit/logs/restore-at-boot-NNNN.txt.
#                     Nothing in the boot path waits for this script: our
#                     components start as in 0.6.4.
#   pcm4-log.txt      logging for this boot: at 1 and 3 min, every 5 min to 30
#                     min and every 10 min to 2 h (0.8.5-rc5) after boot.sh
#                     started, a status snapshot and our /tmp logs go to
#                     pcm4ac-kit/bootlogs/boot-NNNN/ (counter kept on the card,
#                     last 20 boots kept, 2 MB per boot), then this exits.
#                     A log request seen after 240 s is ignored (its
#                     snapshots would be gone); a restore request is taken
#                     at any time in the 600 s window.
#                     0.6.14: a card the unit still has read-only (cold
#                     boots: read-only at 1-2 s, writable by minute 2) is
#                     retried every 5 s, remounting the SD card each time,
#                     until 120 s after start; the 1 min snapshot is taken
#                     on time into RAM and copied to the card once it is
#                     writable (the stock HMI log is a fixed-size RAM ring:
#                     a busy boot had lost its first 13 s by 86 s).
#                     The restore request waits the same way before its
#                     rename.
#                     0.7.5: the PCM's own start-up trace (system log
#                     channel BENCH_Startup: start-up queue, last mode,
#                     domain states, "HMI STARTUP FINISHED") is taken into
#                     RAM when the request is seen, then every 20 s until
#                     120 s and at each snapshot, merged without duplicates
#                     (startup-log.txt, first 1500 lines). If the HMI has
#                     not set /tmp/startupFinishedFlag by 120 s, the HMI
#                     process's thread states (pidin, a read-only query) go
#                     to hmi-threads-120s.txt. No signal is sent to the HMI:
#                     SIGQUIT left the MU0815 J9 running in the emulator but
#                     wrote no thread dump anywhere (stderr is the serial
#                     console), so there is nothing to collect that way.
#   neither           a card without a request stops the watch 60 s after
#                     it appeared (requests go on the card that is in the
#                     slot at start-up, or one inserted before any card);
#                     with no card at all this exits at 600 s. A card
#                     inserted after that is ignored until the next boot.
# Nothing from the card is executed: the card supplies the request file and
# the destination only. The SD card is the only volume this remounts writable
# (the restore remounts /mnt/app as the GEM restore does). Same privacy as
# Collect: no VIN, MAC, Wi-Fi name/passphrase, phone identifiers or routes.
set -u
umask 077
export PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin:/mnt/app/armle/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin:${PATH:-}
export LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
unset LD_PRELOAD 2>/dev/null || :
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
root=$prefix/mnt/app/root/pcm4-wireless
wired_copy=$prefix/mnt/app/root/pcm4-bootcard
# This copy's folder: the wireless install or the wired copy; nothing else.
home=${0%/*}
case $home in
    "$root") copy=wireless ;;
    "$wired_copy") copy=wired ;;
    *) exit 0 ;;
esac
state=$prefix/mnt/persist/pcm4-wireless
run=$prefix/ramdisk/var/run
ram=$run/pcm4-wireless
gate=$run/pcm4-bootcard
tmp=$prefix/tmp
projection=$prefix/mnt/app/root/pcm4-projection
slots="$prefix/fs/sda0 $prefix/fs/sdb0"
# 0.7.14: 10 and 15 min added (0.6.5-0.7.13: 1, 3, 5 min). 0.8.5-rc5: every
# 5 min to 30 min, then every 10 min to 2 h (long drives; the card folder cap
# still applies).
log_times="60 180 300 600 900 1200 1500 1800 2400 3000 3600 4200 4800 5400 6000 6600 7200"
log_cap=2097152
keep_boots=20
card_wait=20
watch_until=600
log_until=240
card_grace=60
# 0.6.14: how long a read-only card is retried (s after start).
write_wait=120
# 0.7.5: start-up trace takes (every $startup_every s until $startup_until s,
# then with each snapshot), lines kept, and when an unfinished HMI start-up
# gets its thread states listed.
startup_every=20
startup_until=120
startup_lines=1500
startup_flag=$tmp/startupFinishedFlag
# Display manager query tool: only this verified build runs (CN K0816/MU0815
# /eso/bin/apps/dmdt 2.11.27). Its "gc" and "gs" commands were disassembled:
# connect, CDMDTInterface::getContexts / getSystemInformation, disconnect,
# exit; no declare/switch/debug/screenshot call on those paths. Any other
# dmdt is not run. sc/dc/sb/dm/ts are never used.
dmdt_tool=$prefix/mnt/app/eso/bin/apps/dmdt
dmdt_sha256=b6aafec2707f2e5c90c54900b6d69d66aefdb8590bbd76f9cb0707f3fe991a74
addon_jar=$prefix/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar
hook=
if [ -n "$prefix" ]; then
    # Host tests only (never set on the unit): a script run at each step with
    # the elapsed seconds, and a stand-in for the SD remount.
    hook=${PCM4_BOOTCARD_HOOK:-}
    dmdt_sha256=${PCM4_BOOTCARD_DMDT_SHA256:-$dmdt_sha256}
fi
# One run per boot: each launcher (wireless boot.sh, wired lsd.sh) starts a
# copy only after creating the RAM gate itself (mkdir), so the second
# launcher of a boot starts nothing.
[ -d "$gate" ] || mkdir -p "$gate" 2>/dev/null || exit 0
t=0
# Collect shows whether this ran (result.txt) and whether it still runs (pid).
echo "$$" > "$gate/pid" 2>/dev/null || :
trap 'rm -f "$gate/pid"' 0
trap 'exit 1' 1 2 15

say() { echo "t=${t}s $*" >> "$gate/result.txt" 2>/dev/null || :; }

# One second (host tests: the hook stands in for the clock).
tick() {
    if [ -n "$hook" ]; then
        t=$((t + 1))
        sh "$hook" "$t" 2>/dev/null || :
    else
        sleep 1
        t=$((t + 1))
    fi
}

# Five seconds in one sleep (one process start instead of five) for the long
# watch; the test hook still sees every second.
tick5() {
    if [ -n "$hook" ]; then
        n=0
        while [ "$n" -lt 5 ]; do tick; n=$((n + 1)); done
    else
        sleep 5
        t=$((t + 5))
    fi
}

plain_file() { [ -f "$1" ] && [ ! -L "$1" ]; }

remount_card() {
    if [ -n "$prefix" ]; then
        [ -z "${PCM4_BOOTCARD_MOUNT:-}" ] || sh "$PCM4_BOOTCARD_MOUNT" "$1"
    else
        mount -uw "$1"
    fi
}

card_writable() {
    probe=$1/.pcm4-write-probe
    # 0.6.16: probe in a subshell; a failed redirection on the ':' special builtin
    # ends a POSIX shell (dash), which would stop the watcher on a read-only card.
    if (: > "$probe") 2>/dev/null; then rm -f "$probe"; return 0; fi
    case " $slots " in *" $1 "*) ;; *) return 1 ;; esac
    remount_card "$1" >/dev/null 2>&1 || return 1
    (: > "$probe") 2>/dev/null || return 1
    rm -f "$probe"
}

# 0.6.14: a card found read-only is retried every 5 s (SD remount each try)
# until write_wait; it must keep its request file meanwhile.
wait_writable() {
    card_writable "$1" && return 0
    [ "$t" -lt "$write_wait" ] || return 1
    say "card read-only for now; retrying every 5s until ${write_wait}s"
    while [ "$t" -lt "$write_wait" ]; do
        tick5
        plain_file "$1/$2" || { say "$2 gone while waiting for a writable card"; return 1; }
        if card_writable "$1"; then
            say 'card writable now'
            return 0
        fi
    done
    return 1
}

# Next number from a counter on the card, above every existing NAME-N entry.
next_number() {
    counter=$1 folder=$2 name=$3
    n=0
    if plain_file "$counter"; then IFS= read -r n < "$counter" 2>/dev/null || n=0; fi
    case $n in ''|*[!0-9]*) n=0 ;; esac
    [ "${#n}" -le 6 ] || n=0
    n=${n#"${n%%[!0]*}"}
    [ -n "$n" ] || n=0
    highest=$(ls "$folder" 2>/dev/null | sed -n "s/^$name-0*\([0-9][0-9]*\)\(\.txt\)\{0,1\}\$/\1/p" | sort -n | tail -n 1)
    case $highest in ''|*[!0-9]*) highest=0 ;; esac
    [ "${#highest}" -le 6 ] || highest=0
    [ "$highest" -le "$n" ] || n=$highest
    n=$((n + 1))
    echo "$n" > "$counter.new" 2>/dev/null && mv -f "$counter.new" "$counter" 2>/dev/null
    while [ "${#n}" -lt 4 ]; do n=0$n; done
    echo "$n"
}

redact() {
    awk '
        BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex
                c = "[A-HJ-NPR-Z0-9]"; vin = c c c c c c c c c c c c c c c c c }
        /[Ss][Ss][Ii][Dd]|[Pp]assphrase|[Pp]assword|[Ss]erial|[Vv][Ii][Nn]=|[Nn]ame=/ { next }
        { gsub(mac, "<redacted>"); gsub(vin, "<vin?>"); print substr($0, 1, 240) }
    '
}

# Callback and hook logs: as redact, plus lines naming phones, routes or
# places dropped and long identifier-like tokens (UUIDs, 16+ hex digits,
# 15+ digit numbers such as IMSI) replaced.
redact_ids() {
    awk '
        BEGIN { x = "[[:xdigit:]]"; hex = x x; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex
                c = "[A-HJ-NPR-Z0-9]"; vin = c c c c c c c c c c c c c c c c c
                x4 = x x x x; uuid = x4 x4 "-" x4 "-" x4 "-" x4 "-" x4 x4 x4
                long = x4 x4 x4 x4 x "*"; d = "[0-9]"; d5 = d d d d d; num = d5 d5 d5 d "*" }
        /[^ -~]/ { next }
        /[Ss][Ss][Ii][Dd]|[Pp]assphrase|[Pp]assword|[Ss]erial|VIN|[Vv]in[=:]|[Ii][Mm][Ss][Ii]|[Ii][Mm][Ee][Ii]|[Nn]ame[=:"]|device name|phone name|[Ff]riendly|[Rr]oute|[Dd]estination|[Ss]treet|[Aa]ddress|[Ll]atitude|[Ll]ongitude|[Pp]hone number/ { next }
        { gsub(mac, "<redacted>"); gsub(uuid, "<id>"); gsub(long, "<id>"); gsub(vin, "<vin?>"); gsub(num, "<num>")
          print substr($0, 1, 240) }
    '
}

log_copy() {
    plain_file "$tmp/$1" || { echo "-- /tmp/$1: absent"; return 0; }
    echo "-- /tmp/$1 ($(wc -c < "$tmp/$1" 2>/dev/null | awk '{ print $1 + 0 }') bytes, last $2 lines)"
    tail -n "$2" "$tmp/$1" | redact_ids
}

digest_of() {
    if [ -n "$prefix" ]; then
        shasum -a 256 "$1" 2>/dev/null | awk '{ print $1 }'
    else
        "$home/pcm4-verify" "$1" 2>/dev/null
    fi
}

# Our own query child only, stopped after $1 seconds.
bounded() {
    secs=$1 out=$2
    shift 2
    "$@" > "$out" 2>&1 &
    child=$!
    n=0
    while kill -0 "$child" 2>/dev/null; do
        if [ "$n" -ge "$secs" ]; then
            kill "$child" 2>/dev/null
            echo "(query stopped after ${secs}s)" >> "$out"
            break
        fi
        sleep 1
        n=$((n + 1))
    done
    wait "$child" 2>/dev/null || :
}

run_dmdt() {
    (
        IPL_CONFIG_DIR=/etc/eso/production
        LD_LIBRARY_PATH=$LD_LIBRARY_PATH:/mnt/app/eso/lib:/mnt/app/eso/lib/factories
        export IPL_CONFIG_DIR LD_LIBRARY_PATH
        exec "$dmdt_tool" "$1"
    )
}

display_state() {
    echo '== display manager contexts and displays (dmdt gc / gs, read-only queries)'
    if ! plain_file "$dmdt_tool"; then echo 'dmdt absent: skipped'; return 0; fi
    if [ "$(digest_of "$dmdt_tool")" != "$dmdt_sha256" ]; then
        echo 'dmdt is not the verified build: skipped'
        return 0
    fi
    for query in gc gs; do
        echo "-- dmdt $query"
        bounded 5 "$gate/dmdt.out" run_dmdt "$query"
        head -n 120 "$gate/dmdt.out" 2>/dev/null | redact
        rm -f "$gate/dmdt.out"
    done
}

version_of() {
    # MAJOR.MINOR.PATCH with an optional -rcN (0.8.0-rc1).
    sed -n 's/^version=\([0-9.]*\(-rc[0-9][0-9]*\)*\)$/\1/p' "$1/region.conf" 2>/dev/null | sed -n 1p
}

installed_text() {
    if [ -d "$root" ]; then
        echo "wireless CarPlay v$(version_of "$root")"
    else
        echo "Alt Screen only (wired CarPlay, no wireless) v$(version_of "$home")"
    fi
}

addon_identity() {
    echo '== add-on identity'
    echo "$(installed_text); this boot's card watcher: the $copy copy v$(version_of "$home")"
    if plain_file "$addon_jar"; then
        jar_digest=$(digest_of "$addon_jar")
        echo "HMI add-on jar sha256 $jar_digest"
        expected=$(sed -n 's/^pcm4-cluster-addon\.jar|[^|]*|[^|]*|\([0-9a-f]*\)|.*$/\1/p' \
            "$home/restore-kit/pcm4ac-kit/wired/full/manifest" 2>/dev/null | sed -n 1p)
        if [ -z "$expected" ]; then echo 'HMI add-on jar: no installed manifest to compare'
        elif [ "$jar_digest" = "$expected" ]; then echo 'HMI add-on jar: this version (with the settings page)'
        else echo 'HMI add-on jar: differs from this version'
        fi
    else
        echo 'HMI add-on jar: absent'
    fi
    if [ -d "$root" ]; then
        for marker in pcm4ac-hmi-callback identity.manifest; do
            if [ -e "$root/$marker" ]; then echo "present $marker"; else echo "absent $marker"; fi
        done
    else
        echo 'wireless CarPlay: not installed (wireless sections skipped)'
    fi
}

# Stock HMI lines about start-up, last mode, display switching and (0.6.15) CarPlay
# audio focus and DSI registration, if the
# system log has them (bounded tail, identifiers redacted).
stock_hmi_lines() {
    echo '== stock start-up / last mode / display manager lines (system log)'
    if ! command -v sloginfo >/dev/null 2>&1; then echo 'sloginfo unavailable'; return 0; fi
    sloginfo -t 2>/dev/null |
        grep -E 'StartupState|[Ll]astmode|LastMode|enqueue start|trying AGAIN|not calling unlock|DisplayManager|switchContext|[Dd]omain.*(37|SMARTPHONE)|TerminalMode.*(activ|lastmode)|AudioManager|AudioFocusClient|StateHandlerImpl|CarPlayDSI|DSICarPlay|CarPlay.*[Rr]egist' |
        tail -n 160 | redact_ids
}

# 0.8.4: mDNS responder start/stop and error lines (the stock mdnsd and the
# wireless pcm4ac-mdnsd both log as mDNSResponder), with the system log's own
# times, so a responder that died or hung can be matched to the runtime log.
mdns_lines() {
    echo '== mDNS responder lines (system log)'
    if ! command -v sloginfo >/dev/null 2>&1; then echo 'sloginfo unavailable'; return 0; fi
    sloginfo -t 2>/dev/null |
        grep -E 'mDNSResponder.*(starting|stopping|[Ee]rror|[Ff]ail|[Uu]nable|WARNING|[Ss]ocket|bind|SIG)' |
        tail -n 40 | redact_ids
}

# 0.7.5: the PCM's own start-up trace. The system log is a fixed-size ring (a
# busy boot had lost its first 13 s by 86 s), so the lines are taken early and
# often into RAM ($gate/startup.txt) and merged: a line already kept is not
# added again, and only the first $startup_lines lines are kept. Each take is
# a child of its own (this script runs under nice); nothing waits for it
# except a snapshot, for at most 10 s, and a take still running when the next
# one is due is stopped. Identifiers are redacted as in the other logs.
startup_pattern='BENCH_Startup|StartupManager|StartupState|STARTUP FINISHED|[Ll]astmode|LastMode|WaitFor|enqueue start|trying AGAIN|not calling unlock'
startup_pid=
# The launchers start this script under nice where the unit has it (MU1476);
# the MU0815 unit has no nice, so there the log reader runs one priority step
# down through the stock on(1), as lsd.sh starts the HMI with on -p.
startup_low=
if ! command -v nice >/dev/null 2>&1 && command -v on >/dev/null 2>&1; then startup_low='on -p 9'; fi
startup_take() {
    command -v sloginfo >/dev/null 2>&1 || return 0
    if [ -n "$startup_pid" ] && kill -0 "$startup_pid" 2>/dev/null; then
        kill "$startup_pid" 2>/dev/null || :
        say 'start-up trace: a take ran over and was stopped'
    fi
    (
        $startup_low sloginfo -t 2>/dev/null | grep -E "$startup_pattern" | redact_ids > "$gate/startup.take" 2>/dev/null
        [ -f "$gate/startup.txt" ] || : > "$gate/startup.txt"
        cat "$gate/startup.txt" "$gate/startup.take" 2>/dev/null |
            awk -v max="$startup_lines" '!seen[$0]++ { if (++n <= max) print }' > "$gate/startup.new" 2>/dev/null &&
            mv -f "$gate/startup.new" "$gate/startup.txt" 2>/dev/null
        rm -f "$gate/startup.take" "$gate/startup.new" 2>/dev/null
    ) &
    startup_pid=$!
    # Host tests: no race with the test clock.
    [ -z "$hook" ] || wait "$startup_pid" 2>/dev/null || :
}

# A snapshot waits for the take it started, at most 10 s.
startup_copy() {
    startup_take
    n=0
    while [ -n "$startup_pid" ] && kill -0 "$startup_pid" 2>/dev/null && [ "$n" -lt 10 ]; do
        sleep 1
        n=$((n + 1))
    done
    plain_file "$gate/startup.txt" || return 0
    {
        echo '== PCM start-up trace (system log, merged takes, identifiers redacted)'
        cat "$gate/startup.txt"
    } > "$1/startup-log.txt" 2>/dev/null || :
}

# 0.7.5: HMI start-up not finished at $startup_until s (the stock HMI creates
# $startup_flag when its start-up queue is done): list the thread states of
# the HMI process once. pidin only reads the process table; no signal is sent
# (the unit's J9 writes its SIGQUIT thread dump to its own stderr, which this
# script cannot read). Bounded to 10 s.
startup_checked=
startup_check() {
    [ -z "$startup_checked" ] || return 0
    startup_checked=1
    if [ -e "$startup_flag" ]; then
        say "HMI start-up finished before ${t}s"
        return 0
    fi
    say "HMI start-up NOT finished at ${t}s (no startupFinishedFlag): listing the HMI thread states"
    command -v pidin >/dev/null 2>&1 || { say 'pidin unavailable'; return 0; }
    bounded 10 "$gate/hmi-threads.raw" pidin -p j9
    {
        echo "== HMI (j9) thread states at ${t}s: start-up not finished (pidin -p j9, read-only)"
        head -n 400 "$gate/hmi-threads.raw" 2>/dev/null | redact
    } > "$gate/hmi-threads.txt" 2>/dev/null || :
    rm -f "$gate/hmi-threads.raw"
}

tmp_copy() {
    [ -f "$tmp/$1" ] && [ ! -L "$tmp/$1" ] || { echo "-- $1: absent"; return 0; }
    echo "-- $1"
    tail -n "$2" "$tmp/$1" | grep -E '^[A-Za-z0-9 ._=:,()/<>#+*;!-]*$' | cut -c 1-200
}

presence() {
    where=$1
    shift
    for name in "$@"; do
        if [ -e "$where/$name" ]; then echo "present ${where#"$prefix"}/$name"; else echo "absent ${where#"$prefix"}/$name"; fi
    done
}

# Our own status files only (as recover.sh snapshot()).
status_snapshot() {
    echo "== ${t}s after the add-on boot script started"
    echo '== uptime'
    uptime 2>/dev/null || echo 'uptime unavailable'
    echo '== flags'
    if [ -d "$root" ]; then
        presence "$ram" decided active runtime-started runtime.pid firewall.saved identity.running filter.applied
        presence "$state" enabled trial.pending trial.consumed resetting
        presence "$tmp" dhcp.opts carplay_si_control.sock
    else
        echo 'wireless CarPlay: not installed'
    fi
    presence "$projection" enabled autostart settings-enabled page-enabled initialize-settings
    presence "$tmp" pcm4-cluster-disable pcm4-renderer-stop
    echo '== boot decision and stock service hold times'
    if plain_file "$ram/runtime.log"; then
        grep -E '^(Boot: |Identity: |Peer boot decision|Firewall mode|Restore request)' "$ram/runtime.log" | redact | head -n 20
    fi
    echo '== HMI status files'
    tmp_copy pcm4-hmi-health.txt 40
    tmp_copy pcm4ac-page-health 10
    tmp_copy pcm4ac-hmi-input 5
    tmp_copy pcm4-db-health 20
    tmp_copy pcm4-flags-state 20
    tmp_copy pcm4-cluster-ready 10
    tmp_copy pcm4-cluster-ready.next 10
    tmp_copy pcm4-db-response 10
    tmp_copy pcm4-video-health.txt 10
    for slot in a b; do
        if plain_file "$tmp/pcm4-db-settings-$slot"; then
            echo "-- pcm4-db-settings-$slot ($(wc -c < "$tmp/pcm4-db-settings-$slot" | awk '{ print $1 + 0 }') bytes)"
            tail -n 20 "$tmp/pcm4-db-settings-$slot" | grep -E '^[A-Za-z0-9 ._=:,()/<>#+*;!-]*$' | cut -c 1-200
        else
            echo "-- pcm4-db-settings-$slot: absent"
        fi
    done
    addon_identity
    # Not captured (needs a stock persistence/DSI client, i.e. writes or
    # identifiers): persisted last mode, TerminalMode activeDevicePreference,
    # start-up domain state.
    echo '== persisted last mode / activeDevicePreference: not readable without a stock persistence client (not captured)'
    echo '== /tmp pcm4 names'
    ls -l "$tmp" 2>/dev/null | grep pcm4 | cut -c 1-200 | head -n 100
}

folder_bytes() {
    ls -l "$1" 2>/dev/null | awk '{ s += $5 } END { print s + 0 }'
}

# --- pcm4-log.txt: three snapshots of this boot to the card -----------------
write_logs() {
    dir=$1 label=$2
    [ -d "$dir" ] || { say "log folder gone at ${label}s (card removed?); skipped"; return 0; }
    used=$(folder_bytes "$dir")
    if [ "$used" -ge "$log_cap" ]; then
        say "log folder reached $log_cap bytes; ${label}s skipped"
        return 0
    fi
    {
        status_snapshot
        mdns_lines
        echo '== this boot'
        cat "$gate/result.txt" 2>/dev/null
    } > "$dir/snap-${label}s.txt" 2>/dev/null || { say "cannot write snap-${label}s (card removed?)"; return 0; }
    if plain_file "$ram/runtime.log"; then
        tail -n 1500 "$ram/runtime.log" | redact > "$dir/runtime.txt" 2>/dev/null || :
    fi
    if plain_file "$ram/iap2-align.log"; then
        tail -n 300 "$ram/iap2-align.log" | redact > "$dir/iap2-align.txt" 2>/dev/null || :
    fi
    if plain_file "$ram/wifi-ap.log"; then
        tail -n 600 "$ram/wifi-ap.log" | redact > "$dir/wifi-ap.txt" 2>/dev/null || :
    fi
    # 0.8.0-rc3: the hotspot marker the patched uaputl writes (started/stopped), at this snapshot.
    if plain_file "$ram/hotspot"; then
        echo "hotspot marker at ${label}s: $(sed -n 1p "$ram/hotspot")" >> "$dir/wifi-ap.txt" 2>/dev/null || :
    fi
    tmp_copy pcm4-hmi.log 300 > "$dir/hmi-log.txt" 2>/dev/null || :
    startup_copy "$dir"
    if plain_file "$gate/hmi-threads.txt"; then
        cp "$gate/hmi-threads.txt" "$dir/hmi-threads-${startup_until}s.txt" 2>/dev/null || :
    fi
    {
        log_copy pcm4-smi-callback.log 1500
        log_copy pcm4-boot-audio.log 100
        log_copy pcm4-pair-window.log 100
        log_copy pcm4-bt-callback.log 500
        log_copy carplay_hook.log 1500
        log_copy carplay_wrapper.log 100
        log_copy pcm4-hook.log 300
    } > "$dir/callbacks-hook.txt" 2>/dev/null || :
    {
        display_state
        stock_hmi_lines
    } > "$dir/display-${label}s.txt" 2>/dev/null || :
    sync
    say "logs written at ${label}s"
}

# Card folder for this boot: counter, rotation to the last $keep_boots.
open_boot_dir() {
    base=$1/pcm4ac-kit/bootlogs
    mkdir -p "$base" 2>/dev/null || { say 'cannot create pcm4ac-kit/bootlogs'; return 1; }
    number=$(next_number "$base/counter" "$base" boot)
    dir=$base/boot-$number
    mkdir "$dir" 2>/dev/null || { say "cannot create boot-$number"; return 1; }
    say "logging to pcm4ac-kit/bootlogs/boot-$number"
    # Keep the last $keep_boots boot folders.
    ls "$base" 2>/dev/null | sed -n 's/^boot-\([0-9][0-9]*\)$/\1/p' | sort -n > "$gate/boots" 2>/dev/null
    total=$(wc -l < "$gate/boots" 2>/dev/null | awk '{ print $1 + 0 }')
    drop=$((total - keep_boots))
    while [ "$drop" -gt 0 ] && IFS= read -r old; do
        case $old in ''|*[!0-9]*) continue ;; esac
        [ "boot-$old" = "boot-$number" ] || rm -rf "$base/boot-$old"
        drop=$((drop - 1))
    done < "$gate/boots"
    rm -f "$gate/boots"
    sync
}

# 0.6.14: a card still read-only at start (cold boots: read-only at 1-2 s,
# writable by minute 2) is retried every 5 s, remounting it each time, until
# $write_wait. Snapshots due meanwhile are taken on time into RAM ($gate/staged,
# ramdisk, never flash): the stock HMI log is a fixed-size RAM ring (a busy
# wireless boot had lost its first 13 s by 86 s), so a late snapshot can miss
# the start-up. They go to the card once it is
# writable; if it never is, nothing is kept.
boot_logs() {
    sd=$1
    staged=
    if card_writable "$sd"; then
        open_boot_dir "$sd" || return 0
    else
        say "card read-only for now; retrying every 5s until ${write_wait}s, snapshots kept in RAM meanwhile"
        staged=$gate/staged
        rm -rf "$staged"
        mkdir -p "$staged" 2>/dev/null || { say 'cannot stage in RAM: no logs'; return 0; }
        dir=$staged
    fi
    startup_take
    for when in $log_times; do
        while [ "$t" -lt "$when" ]; do
            tick
            if [ "$t" -le "$startup_until" ] && [ $((t % startup_every)) = 0 ]; then startup_take; fi
            [ "$t" -lt "$startup_until" ] || startup_check
            [ -n "$staged" ] || continue
            [ $((t % 5)) = 0 ] || continue
            if ! plain_file "$sd/pcm4-log.txt"; then
                say 'pcm4-log.txt gone while waiting for a writable card'
                rm -rf "$staged"
                return 0
            fi
            if card_writable "$sd"; then
                say 'card writable now'
                open_boot_dir "$sd" || { rm -rf "$staged"; return 0; }
                cp "$staged"/* "$dir/" 2>/dev/null || :
                rm -rf "$staged"
                staged=
                sync
                say 'staged snapshots copied to the card'
            elif [ "$t" -ge "$write_wait" ]; then
                say 'pcm4-log.txt found but the card is read-only: no logs'
                rm -rf "$staged"
                return 0
            fi
        done
        write_logs "$dir" "$(echo "$when" | awk '{ s = $1 ""; while (length(s) < 3) s = "0" s; print s }')"
    done
    if [ -n "$staged" ]; then
        say 'pcm4-log.txt found but the card is read-only: no logs'
        rm -rf "$staged"
        return 0
    fi
    say 'logging done'
}

# --- pcm4-restore.txt: restore from the files installed on the unit --------
# The installed restore kit (payload restore-kit/ plus the installed scripts)
# is copied to RAM and checked against payload.sha256 first: the restore
# removes $root and the wired copy while it runs. Each copy uses its own
# folder ($home): the wireless install or /mnt/app/root/pcm4-bootcard.
digest_ok() {
    if [ -n "$prefix" ]; then
        actual=$(shasum -a 256 "$1" 2>/dev/null) || return 1
        [ "${actual%% *}" = "$2" ]
    else
        "$home/pcm4-verify" "$1" "$2" >/dev/null 2>&1
    fi
}

kit_file() {
    rel=$1 dest=$2
    plain_file "$home/$rel" || { echo "restore kit: $rel missing"; return 1; }
    expected=$(awk -v name="$rel" '$2 == name && NF == 2 { print $1; exit }' "$home/payload.sha256")
    [ "${#expected}" -eq 64 ] || { echo "restore kit: $rel not in payload.sha256"; return 1; }
    mkdir -p "${dest%/*}" && cp "$home/$rel" "$dest" && chmod 700 "$dest" &&
        digest_ok "$dest" "$expected" || { echo "restore kit: $rel differs from its record"; return 1; }
}

build_kit() {
    kit=$1
    rm -rf "$kit"
    mkdir -p "$kit/pcm4-wireless" "$kit/pcm4ac-kit" || return 1
    plain_file "$home/payload.sha256" || { echo 'restore kit: payload.sha256 missing'; return 1; }
    for rel in qnx-tools.sh pcm4-verify region.conf dispatch/btstack dispatch/smartphone_integrator; do
        kit_file "$rel" "$kit/pcm4-wireless/$rel" || return 1
    done
    for rel in manage.sh carplay.sh factory.sha256 saved-pf.sha256; do
        kit_file "restore-kit/$rel" "$kit/pcm4-wireless/$rel" || return 1
    done
    if plain_file "$home/saved-profiles.sh"; then
        kit_file saved-profiles.sh "$kit/pcm4-wireless/saved-profiles.sh" || return 1
        while read -r digest rel extra; do
            kit_file "$rel" "$kit/pcm4-wireless/$rel" || return 1
        done < "$kit/pcm4-wireless/saved-pf.sha256"
    fi
    for rel in wired/action.sh wired/complete.sh wired/known-variants.manifest wired/full/manifest \
        integration/install.sh integration/pcm4-verify pcm4tools.exe; do
        kit_file "restore-kit/pcm4ac-kit/$rel" "$kit/pcm4ac-kit/$rel" || return 1
    done
    cp "$home/payload.sha256" "$kit/pcm4-wireless/payload.sha256"
}

restore_now() {
    kit=$run/pcm4-restore-kit
    echo "== restore from the installed files at ${t}s"
    if ! build_kit "$kit"; then
        rm -rf "$kit"
        echo 'RESTORE NOT RUN: the installed restore files are incomplete. Use the GEM Restore stock or the recovery card.'
        return 1
    fi
    result=0
    sh "$kit/pcm4-wireless/carplay.sh" restore "$kit/pcm4-wireless" || result=$?
    if [ "$result" != 0 ] && [ -d "$root" ]; then
        # As GEM: the wireless runtime may still be stopping (it was starting
        # with this boot). One more attempt after it had time to stop.
        echo "== first attempt exit=$result; retrying in 20 s"
        n=0
        while [ "$n" -lt 20 ]; do tick; n=$((n + 1)); done
        result=0
        sh "$kit/pcm4-wireless/carplay.sh" restore "$kit/pcm4-wireless" || result=$?
    fi
    rm -rf "$kit"
    sync
    if [ "$result" = 0 ]; then
        echo "== restore finished (exit=0) at ${t}s. It ran while the system was running:"
        echo '== the stock files take effect at the NEXT restart. Restart the PCM now.'
    else
        echo "== restore FAILED (exit=$result) at ${t}s. Restart the PCM and use GEM Restore stock or the recovery card."
    fi
    return "$result"
}

boot_restore() {
    sd=$1
    if ! wait_writable "$sd" pcm4-restore.txt || ! mv -f "$sd/pcm4-restore.txt" "$sd/pcm4-restore-done.txt" 2>/dev/null; then
        say 'pcm4-restore.txt found but the card cannot be written: restore skipped'
        return 0
    fi
    sync
    logs=$sd/pcm4ac-kit/logs
    mkdir -p "$logs" 2>/dev/null || { say 'cannot create pcm4ac-kit/logs'; return 0; }
    number=$(next_number "$logs/restore-at-boot.counter" "$logs" restore-at-boot)
    log=$logs/restore-at-boot-$number.txt
    say "restore requested; log pcm4ac-kit/logs/restore-at-boot-$number.txt"
    {
        echo 'PCM4 restore requested by pcm4-restore.txt at boot (renamed to pcm4-restore-done.txt).'
        echo "Installed: $(installed_text). The restore runs on the running system (as GEM Restore stock, from the $copy copy's files); stock takes effect at the next restart."
        echo "Request seen at ${t}s after the add-on boot script started; uptime: $(uptime 2>/dev/null)"
        echo 'Waiting 60 s so the system finishes starting.'
    } > "$log" 2>&1
    sync
    start=$t
    while [ "$t" -lt $((start + 60)) ]; do tick; done
    {
        echo "== restore starts at ${t}s; uptime: $(uptime 2>/dev/null)"
        status_snapshot
    } >> "$log" 2>&1
    sync
    result=0
    restore_now >> "$log" 2>&1 || result=$?
    echo "== restore ended at ${t}s; uptime: $(uptime 2>/dev/null)" >> "$log" 2>&1
    sync
    say "restore exit=$result"
}

# --- watch the card slots ---------------------------------------------------
found= kind= seen= noted=
while :; do
    for sd in $slots; do
        [ -d "$sd" ] || continue
        [ -n "$seen" ] || seen=$t
        if plain_file "$sd/pcm4-restore.txt"; then found=$sd kind=restore; break; fi
    done
    if [ -z "$kind" ] && [ "$t" -le "$log_until" ]; then
        for sd in $slots; do
            if [ -d "$sd" ] && plain_file "$sd/pcm4-log.txt"; then found=$sd kind=log; break; fi
        done
    fi
    [ -z "$kind" ] || break
    # One note when the first look is over: 2 s after a card appeared (both
    # slots settle) or at $card_wait s. The watch goes on either way.
    if [ -z "$noted" ]; then
        if [ -n "$seen" ] && [ "$t" -ge $((seen + 2)) ]; then
            noted=1
            say "card without a request yet; watching the slots until $((seen + card_grace))s"
        elif [ "$t" -ge "$card_wait" ]; then
            noted=1
            say "no card yet; watching the slots until ${watch_until}s"
        fi
    fi
    [ "$t" -lt "$watch_until" ] || break
    # 0.6.12: a card in the slot without a request ends the watch early.
    [ -z "$seen" ] || [ "$t" -lt $((seen + card_grace)) ] || break
    if [ "$t" -lt "$card_wait" ]; then
        tick
    else
        tick5
    fi
done

case $kind in
    restore)
        say "pcm4-restore.txt on ${found#"$prefix"}"
        boot_restore "$found"
        ;;
    log)
        say "pcm4-log.txt on ${found#"$prefix"}"
        boot_logs "$found"
        ;;
    *)
        if [ -n "$seen" ]; then say "no request ${card_grace}s after the card appeared: nothing to do"
        else say 'no card by the end of the watch: nothing to do'; fi
        ;;
esac
exit 0
