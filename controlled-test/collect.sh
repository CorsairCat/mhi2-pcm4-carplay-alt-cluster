#!/bin/sh
# Run from a removable-media folder using an already available QNX shell.
# Reads system files; writes only to a NEW directory chosen by the owner.
set -eu
if [ "$#" -ne 1 ]; then
    echo 'usage: sh collect.sh /absolute/removable-media/new-results-folder' >&2
    exit 2
fi
[ "$(uname -s)" = QNX ] || { echo 'QNX required' >&2; exit 2; }
case "$1" in /*) ;; *) echo 'Absolute destination required' >&2; exit 2 ;; esac
mkdir "$1" # deliberately refuse to overwrite an existing collection
out=$1
exec >"$out/collection.txt" 2>&1
echo "Collection clock: see node/version and result directory identifier"
uname -a
port_script=$(cd "$(dirname "$0")" && echo "$PWD")/ports.sh
if [ -f "$port_script" ]; then
    if sh "$port_script" > "$out/ports.txt" 2>&1; then
        echo 'Port diagnostics saved: ports.txt'
    else echo 'Port diagnostics incomplete: inspect ports.txt';fi
fi
export IPL_CONFIG_DIR=/etc/eso/production
echo 'FILESYSTEM SNAPSHOT (read only)'
mount > "$out/mount.txt" 2>&1 || echo 'Mount-table query failed'
cat "$out/mount.txt"
for path in /mnt/app /mnt/system /fs/sda0 /tmp; do
    echo "df $path"
    df "$path" || echo "df unavailable for $path"
done > "$out/df.txt" 2>&1
cat "$out/df.txt"
ls -ld / /tmp /dev/shmem /mnt/app /mnt/app/root /mnt/system /fs/sda0 > "$out/paths.txt" 2>&1 || echo 'Some diagnostic paths absent'
cat "$out/paths.txt"
complete=1
# Resolve relative to this script, not the caller's current directory.
capture=$(cd "$(dirname "$0")" && echo "$PWD")/bin/diag-stdio.so
if [ -x /eso/bin/apps/dmdt ] && [ -f "$capture" ]; then
    for query in gs gd gc; do
        echo
        echo "dmdt $query"
        if LD_PRELOAD="$capture" /eso/bin/apps/dmdt "$query" > "$out/dmdt-$query.txt" 2> "$out/dmdt-$query-stderr.txt"; then
            query_result=0
        else
            query_result=$?
            complete=0
        fi
        cat "$out/dmdt-$query.txt"
        cat "$out/dmdt-$query-stderr.txt"
        echo "QUERY EXIT: $query=$query_result"
        if [ ! -s "$out/dmdt-$query.txt" ]; then
            echo "QUERY INCOMPLETE: $query produced no stdout"
            complete=0
        fi
    done
else
    echo 'MISSING: /eso/bin/apps/dmdt or diagnostic stdout helper'
    complete=0
fi
for item in /var/dm_force_res /var/dm_force_res_aspect; do
    if [ -e "$item" ]; then echo "PRESENT: $item"; else echo "ABSENT: $item"; fi
done
# Preserve candidate libraries for HOST-side hashes. Record every found path:
# mounted app layout is not assumed to equal the extracted filesystem layout.
mkdir "$out/libraries"
for name in libnvss_video.so libKD.so libnvmedia.so libnvtvmr.so libnvdc.so libairplay.so; do
    found=0
    for base in /armle/lib /armle/usr/lib /lib /usr/lib /eso/lib /mnt/app/armle/lib /mnt/app/eso/lib; do
        if [ -f "$base/$name" ]; then
            id=$(echo "$base" | sed 's,/,_,g')
            cp "$base/$name" "$out/libraries/${id}__${name}"
            echo "COPIED: $base/$name -> libraries/${id}__${name}"
            found=1
        fi
    done
    [ "$found" -eq 1 ] || echo "NOT FOUND IN CANDIDATE PATHS: $name"
done
if [ "$complete" = 1 ]; then
    echo 'Collection complete. Return this directory privately; do not commit vehicle libraries.'
else
    echo 'COLLECTION INCOMPLETE: retain files for review; do not advance stages.'
    exit 2
fi
