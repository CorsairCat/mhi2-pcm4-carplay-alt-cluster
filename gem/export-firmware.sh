#!/bin/sh
# Export a fixed set of firmware inputs to SD1 from the MMX node.
set -eu
export PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/media/gracenote/bin:/mnt/app/armle/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin
export LD_LIBRARY_PATH=/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib
unset LD_PRELOAD || :

sd=/net/mmx/fs/sda0
[ "$(uname -s)" = QNX ] || { echo 'QNX required'; exit 2; }
if [ -f /usr/apps/MIBRoot ]; then
    [ "${1-}" != --mmx ] || { echo 'MMX dispatch failed'; exit 2; }
    exec on -f mmx /bin/sh "$sd/pcm4-firmware/export.sh" --mmx
fi

verify=$sd/pcm4-firmware/pcm4-verify
tools=$sd/pcm4-firmware/pcm4tools.exe
stamp=$("$tools" stamp 2>/dev/null) || stamp=
case "$stamp" in ''|*[!0-9-]*) stamp=boot ;; esac
output=$sd/pcm4-firmware/exports
if ! mkdir -p "$output" || ! ( : > "$output/.write-$$" ); then
    echo 'Requesting writable SD1.'
    mount -uw "$sd" || exit 2
    mkdir -p "$output"
    : > "$output/.write-$$"
fi
rm -f "$output/.write-$$"
out=$output/$stamp-$$
mkdir "$out"
echo "Exporting firmware files. Wait for the result before removing SD1."
echo "Output: $out"
uname -a > "$out/platform.txt"
: > "$out/SHA256SUMS"
: > "$out/sources.txt"
status=0
jxe_hash=

capture() {
    name=$1
    cp "$2" "$out/$name" &&
        hash=$("$verify" "$out/$name") &&
        [ "${#hash}" -eq 64 ] &&
        "$verify" "$2" "$hash"
}

collect() {
    required=$1
    shift
    name=$1
    shift
    for source in "$@"; do
        [ -f "$source" ] || continue
        if capture "$name" "$source"; then
            echo "$hash  $name" >> "$out/SHA256SUMS"
            echo "$name  $source" >> "$out/sources.txt"
            if [ "$name" = lsd.jxe ]; then jxe_hash=$hash; fi
            return
        fi
        rm -f "$out/$name"
        echo "COPY FAILED  $name  $source" >> "$out/sources.txt"
        status=2
        return
    done
    echo "MISSING ($required)  $name" >> "$out/sources.txt"
    if [ "$required" = required ]; then status=2; fi
}

report_hmi_classes() {
    reference=
    while IFS='|' read -r digest label; do
        if [ "$digest" = "$jxe_hash" ]; then reference=$label; break; fi
    done < "$sd/pcm4-firmware/hmi-jxe-references.txt"
    echo "JXE SHA-256: ${jxe_hash:-unavailable}"
    if [ -n "$reference" ]; then
        echo "Identical to reviewed stock HMI image: $reference"
        echo 'OEM classes present in this reference image:'
    else
        echo 'HMI reference match unavailable. Confirm targets from the exported JXE offline.'
        echo 'Expected OEM patch targets:'
    fi
    while IFS='|' read -r class role; do
        echo "$class  $role"
    done < "$sd/pcm4-firmware/hmi-class-targets.txt"
}

collect required dio_manager /mnt/app/eso/bin/apps/dio_manager /eso/bin/apps/dio_manager
collect required libairplay.so /mnt/app/eso/lib/libairplay.so /eso/lib/libairplay.so
collect required lsd.sh /mnt/app/eso/hmi/lsd/lsd.sh /eso/hmi/lsd/lsd.sh
collect required lsd.jxe /ifs/lsd.jxe /mnt/app/eso/hmi/lsd/lsd.jxe /eso/hmi/lsd/lsd.jxe
report_hmi_classes > "$out/hmi-classes.txt"
collect required libnvss_video.so /armle/lib/libnvss_video.so /mnt/app/armle/lib/libnvss_video.so
collect optional libKD.so /lib/libKD.so /armle/lib/libKD.so /mnt/app/armle/lib/libKD.so
collect optional libnvmedia.so /armle/usr/lib/libnvmedia.so /mnt/app/armle/usr/lib/libnvmedia.so
collect optional libc.so.3 /proc/boot/libc.so.3 /lib/libc.so.3
collect optional libsocket.so.3 /lib/libsocket.so.3 /proc/boot/libsocket.so.3

# Wireless porting inputs. Paths come from the EU/US boot and app inventories.
# Only named binaries, radio firmware and PF profiles are in scope.
collect optional btstack /mnt/app/eso/bin/apps/btstack /eso/bin/apps/btstack
collect optional smartphone_integrator /mnt/app/eso/bin/apps/smartphone_integrator /eso/bin/apps/smartphone_integrator
collect optional devnp-mrvl_wlan-sdiorm.so /lib/dll/devnp-mrvl_wlan-sdiorm.so /armle/lib/dll/devnp-mrvl_wlan-sdiorm.so /mnt/app/armle/lib/dll/devnp-mrvl_wlan-sdiorm.so
collect optional io-pkt-v6-hc /mnt/app/root/bin-target/io-pkt-v6-hc /usr/sbin/io-pkt-v6-hc /sbin/io-pkt-v6-hc
collect optional io-sdiorm-mib2 /mnt/app/armle/sbin/io-sdiorm-mib2 /armle/sbin/io-sdiorm-mib2
collect optional uaputl /mnt/app/armle/sbin/uaputl /armle/sbin/uaputl
collect optional mdnsd /mnt/app/armle/usr/sbin/mdnsd /armle/usr/sbin/mdnsd
collect optional pfctl /mnt/app/armle/sbin/pfctl /armle/sbin/pfctl
for firmware in w8787_wlan_SDIO_bt_SDIO.bin sd8787_uapsta.bin; do
    collect optional "$firmware" "/mnt/app/var/FwImage/$firmware" "/var/FwImage/$firmware"
done
for profile in pf.conf pf.mlan0.conf pf.ppp0.conf pf.ecm0.conf; do
    collect optional "$profile" "/mnt/system/etc/$profile" "/etc/$profile"
    if [ -d /mnt/persist/pcm4-cn-pf-originals ]; then
        collect optional "$profile.original" "/mnt/persist/pcm4-cn-pf-originals/$profile"
    fi
done
if [ -d /mnt/app/root/pcm4-wireless/wired ]; then
    for service in btstack smartphone_integrator; do
        collect optional "$service.original" "/mnt/app/root/pcm4-wireless/wired/$service"
    done
fi

# A previously installed unit may have patched live launchers. Keep its saved
# copies under separate names and never read an SD backup from another unit.
receipt=/mnt/app/root/pcm4-projection/backup-path
if [ -f "$receipt" ]; then
    backup=$(cat "$receipt")
    case "$backup" in
        /mnt/app/root/pcm4-backup-*)
            case "${backup##*/}" in
                *[!a-zA-Z0-9_-]*) echo 'Unrecognized backup receipt' >> "$out/sources.txt" ;;
                *)
                    collect optional dio_manager.original "$backup/dio_manager.original"
                    collect optional lsd.sh.original "$backup/lsd.sh.original"
                    collect optional backup-manifest "$backup/manifest"
                    ;;
            esac ;;
        *) echo 'Unrecognized backup receipt' >> "$out/sources.txt" ;;
    esac
fi

cat "$out/sources.txt"
if [ "$status" -eq 0 ]; then
    echo 'COMPLETE' > "$out/result.txt"
    echo "Export complete: $out"
else
    echo 'INCOMPLETE' > "$out/result.txt"
    echo "Export incomplete. Keep the files and see sources.txt: $out"
fi
exit "$status"
