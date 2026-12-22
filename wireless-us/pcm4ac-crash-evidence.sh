#!/bin/sh
# Collect existing PCM crash records and live module maps.
set -eu
umask 077
out=$1/native-crash
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
mkdir "$out"
programs='dio_manager smartphone_integrator btstack wireless-daemon wireless_runtime wireless_autoconf si_startup dio_owner_exec'

si_log=$prefix/ramdisk/var/run/pcm4-wireless/si.log
runtime_log=$prefix/ramdisk/var/run/pcm4-wireless/runtime.log
if [ -f "$si_log" ] && [ ! -L "$si_log" ]; then
    tail -n 1200 "$si_log" | awk '
        /\[dio-timing\]|\[dio-advert\]|\[dio-aac\]|\[si-drain\]|\[si-settle\]|\[si-publish\]|\[dio-si\] CN wireless vehicle GPS forwarding disabled/ { print }
    ' > "$out/receiver-timing.txt"
    # Full SI and receiver context around a stall, addresses redacted.
    tail -n 400 "$si_log" | awk '
        BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex }
        { gsub(mac, "<redacted>"); print }
    ' > "$out/si-log-tail.txt"
fi

# Receiver hook log (WARN and above unless carplay_verbose exists): /info
# capability decisions, pairing store and peer health. Identifiers redacted.
hook_log=$prefix/tmp/carplay_hook.log
if [ -f "$hook_log" ] && [ ! -L "$hook_log" ]; then
    tail -n 300 "$hook_log" | awk '
        BEGIN {
            hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex
            h4 = "[[:xdigit:]][[:xdigit:]][[:xdigit:]][[:xdigit:]]"
            uuid = h4 h4 "-" h4 "-" h4 "-" h4 "-" h4 h4 h4
        }
        { gsub(mac, "<redacted>"); gsub(uuid, "<uuid>"); print }
    ' > "$out/hook-log-tail.txt"
else
    echo "carplay_hook.log absent" > "$out/hook-log-tail.txt"
fi

if command -v sloginfo >/dev/null 2>&1; then
    sloginfo -t 2>/dev/null | awk '
        BEGIN {
            mac = "[[:xdigit:]][[:xdigit:]]"
            mac = mac ":" mac ":" mac ":" mac ":" mac ":" mac
        }
        /run fault|[Bb]acktrace|[Cc]ore dump|\.core|\[dio-si\]|\[dio-timing\]|\[dio-property\]|\[hook\] FATAL/ {
            gsub(mac, "<redacted>")
            print
        }
    ' | tail -n 240 > "$out/native-slog.txt"
fi

if command -v pidin >/dev/null 2>&1; then
    snapshot() {
        report=$1
        pidin -p "$2" ${3:+"$3"} > "$report" 2>&1 &
        query=$!
        (
            sleep 2
            if kill -0 "$query" 2>/dev/null; then
                echo 'pidin query timed out.' >> "$report"
                kill -KILL "$query" 2>/dev/null || :
            fi
        ) </dev/null >/dev/null 2>&1 &
        watchdog=$!
        wait "$query" || :
        kill -TERM "$watchdog" 2>/dev/null || :
        wait "$watchdog" 2>/dev/null || :
    }
    snapshot "$out/dumper.txt" dumper arguments
    # These are snapshots of surviving processes. The core records the
    # actual faulting PID, its registers, and the stack available at death.
    for program in $programs; do
        snapshot "$out/$program.map.txt" "$program" mapinfo
        snapshot "$out/$program.live-backtrace.txt" "$program" backtrace
    done
    # A name lookup misses an exited or renamed receiver. Query the PIDs SI
    # and the daemon retained by number, so a zombie or live holder shows
    # its process state instead of disappearing from the evidence.
    pids=$(
        {
            [ -f "$si_log" ] && [ ! -L "$si_log" ] && tail -n 1200 "$si_log"
            [ -f "$runtime_log" ] && [ ! -L "$runtime_log" ] && tail -n 1200 "$runtime_log"
        } 2>/dev/null | awk '
            {
                for (i = 1; i <= NF; i++)
                    if ($i ~ /^(child|child_pid|retained_pid|prior_pid|pid)=[0-9]+$/) {
                        split($i, kv, "=")
                        if (kv[2] > 1 && !(kv[2] in seen)) { seen[kv[2]] = 1; order[++n] = kv[2] }
                    }
            }
            END { for (i = n; i > 0 && i > n - 6; i--) print order[i] }
        '
    ) || pids=
    : > "$out/retained-pids.txt"
    for pid in $pids; do
        case $pid in ''|*[!0-9]*) continue ;; esac
        snapshot "$out/.pid.$pid" "$pid" ""
        {
            echo "=== pid $pid"
            cat "$out/.pid.$pid" 2>/dev/null
        } >> "$out/retained-pids.txt"
        rm -f "$out/.pid.$pid"
        snapshot "$out/.pid.$pid" "$pid" arguments
        cat "$out/.pid.$pid" >> "$out/retained-pids.txt" 2>/dev/null || :
        rm -f "$out/.pid.$pid"
    done
fi

if ! command -v wc >/dev/null 2>&1; then
    echo 'Core files could not be size-checked because wc is unavailable.' > "$out/cores.txt"
    exit 0
fi

# The dumper command line can specify a different output location.
# Only accept a plain absolute path from the exact dumper command.
dump_dir=
if [ -f "$out/dumper.txt" ]; then
    dump_dir=$(awk '
        $1 ~ /^[0-9]+$/ && $2 ~ /(^|\/)dumper$/ {
            for (i = 3; i < NF; i++)
                if ($i == "-d" && $(i+1) ~ /^\/[A-Za-z0-9_\/.\-]+$/) {
                    print $(i+1)
                    exit
                }
        }
    ' "$out/dumper.txt")
fi
case "$dump_dir" in /|*/../*|*/..|*/./*|*/.) dump_dir= ;; esac

{
    count=0
    for dir in "$dump_dir" /var/dumps /tmp /var/log /mnt/system/var/dumps /; do
        [ -n "$dir" ] && [ -d "$prefix$dir" ] || continue
        for program in $programs; do
            for core in "$prefix$dir/$program.core" "$prefix$dir/$program.core.gz" \
                "$prefix$dir/$program".*.core "$prefix$dir/$program".*.core.gz; do
                [ -f "$core" ] && [ ! -L "$core" ] || continue
                name=${core##*/}
                [ ! -e "$out/$name" ] || continue
                bytes=$(wc -c < "$core" | awk 'NR == 1 { print $1 }')
                case "$bytes" in ''|*[!0-9]*) continue ;; esac
                if [ "$bytes" -eq 0 ] || [ "$bytes" -gt 8388608 ] || [ "$count" -ge 4 ]; then
                    echo "Skipped $core ($bytes bytes)."
                elif cp "$core" "$out/$name"; then
                    count=$((count + 1))
                    echo "Saved $core ($bytes bytes)."
                else
                    rm -f "$out/$name"
                    echo "Copy failed for $core."
                fi
            done
        done
    done
    [ "$count" -ne 0 ] || echo 'No eligible wireless core was found.'
} > "$out/cores.txt"
