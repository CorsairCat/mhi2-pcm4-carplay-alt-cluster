#!/bin/sh
# Benign execution checks. Writes only an exclusive scratch directory on SD1.
base=/net/mmx/fs/sda0/pcm4-tests
export PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin:/mnt/app/armle/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin
export LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
echo 'PCM4 COMMAND CHECK r8-menu20'
failed=0
for name in sh on uname mkdir cat cp mv rm chmod sleep tail dirname df awk sed pidin ls mount sync; do
    if command -v "$name"; then :; else echo "MISSING COMMAND: $name";failed=1;fi
done
[ "$failed" = 0 ] || { echo 'COMMAND CHECK FAIL: missing commands; no native tests started.';exit 2; }
[ "$(uname -s)" = QNX ] || { echo 'QNX required';exit 2; }
[ ! -f /usr/apps/MIBRoot ] || { echo 'Run command check on MMX';exit 2; }
tools="$base/pcm4tools.exe"
"$tools" stamp || exit 2
scratch="$base/cmdcheck-$$"
mkdir "$scratch" || exit 2
cleanup() {
    rm -f "$scratch/a" "$scratch/b" "$scratch/c" "$scratch/out"
    [ ! -d "$scratch/sub" ] || "$tools" rmdir "$scratch/sub"
    "$tools" rmdir "$scratch"
}
trap cleanup EXIT
set -e
mkdir -p "$scratch/sub"
echo 'PCM4 command check' > "$scratch/a"
cp -p "$scratch/a" "$scratch/b"
chmod 755 "$scratch/b"
mv "$scratch/b" "$scratch/c"
cat "$scratch/c" > "$scratch/out"
[ "$(tail -n 1 "$scratch/out")" = 'PCM4 command check' ]
[ "$(dirname "$scratch/c")" = "$scratch" ]
[ "$(echo /a/b | sed 's,/,_,g')" = _a_b ]
[ "$(echo '/dev/test 1 1 1 1 /fs/sda0' | awk '$6 == "/fs/sda0" {print $1}')" = /dev/test ]
sleep 1 &
child=$!
kill -0 "$child"
wait "$child"
ls -ld "$scratch" > /dev/null
df "$base" > /dev/null
mount > /dev/null
sync
pidin ar > "$scratch/out"
/bin/sh -c ':'
# This is an explicit benign check of the Qnet launch form used from RCC.
on -f mmx /bin/sh -c ':'
"$tools" rmdir "$scratch/sub"
cleanup
trap - EXIT
echo 'COMMAND CHECK PASS: required commands executed; scratch removed.'
