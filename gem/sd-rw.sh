#!/bin/sh
# Explicit SD1-only remount. No persistent mount-policy or application edits.
base=/net/mmx/fs/sda0/pcm4-tests
export PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin:/mnt/app/armle/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin
export LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
unset LD_PRELOAD
[ "$(uname -s)" = QNX ] || { echo 'QNX required'; exit 2; }
if [ "${1-}" != --mmx ] && [ -f /usr/apps/MIBRoot ]; then
    exec on -f mmx /bin/sh "$base/sd-rw.sh" --mmx
fi
[ ! -f /usr/apps/MIBRoot ] || { echo 'MMX execution required'; exit 2; }
sd=/fs/sda0
probe="$sd/pcm4-tests/sdprobe.exe"
[ -f "$probe" ] || { echo 'PATCH diagnostic payload not found on local SD1; no mounts changed.'; exit 2; }
echo 'SD1 REMOUNT r7-menu10: local MMX /fs/sda0 only'
echo 'Initial SD write check:'
if "$probe" "$sd"; then
    echo 'SD1 WRITE PASS: already writable; no remount required.'
    exit 0
fi
echo 'Requesting: mount -uw /fs/sda0'
mount -uw "$sd"
result=$?
echo "mount -uw returned $result; checking actual writes:"
if "$probe" "$sd"; then
    echo 'SD1 WRITE PASS: remount verified by real writes.'
    exit 0
fi
# The supplied Porsche remountSDCard.sh obtains the device from df column 6.
# Restrict its device-backed remount to one exact SD1 row and one /dev path.
echo 'SD1 still not writable; inspecting its backing device:'
listing=$(df)
echo "$listing"
device=$(echo "$listing" | awk '$6 == "/fs/sda0" {print $1}')
case "$device" in
    /dev/*) ;;
    *) echo 'Cannot identify one SD1 device; no further mount attempted.'; exit 2 ;;
esac
case "$device" in
    *[!a-zA-Z0-9_./-]*) echo 'Ambiguous SD1 device; stopped.'; exit 2 ;;
esac
echo "Requesting: mount -o remount,rw $device /fs/sda0"
mount -o remount,rw "$device" "$sd"
result=$?
echo "Device remount returned $result; checking actual writes:"
if "$probe" "$sd"; then
    echo 'SD1 WRITE PASS: device remount verified by real writes.'
    exit 0
fi
echo 'SD1 WRITE FAIL: retain full console output. No projection tests started.'
exit 2
