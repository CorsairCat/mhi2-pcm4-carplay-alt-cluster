#!/bin/sh
# Export firmware inputs to SD1 from the MMX node: a fixed named set (tools
# read these by name), the version, and a porting set that mirrors the stock
# binaries, libraries and configuration a new firmware variant needs.
# Uses only commands listed in gem/check-commands.sh plus the card's tools.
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
echo "Exporting firmware files. This takes several minutes."
echo "Wait for the result before removing SD1."
echo "Output: $out"
uname -a > "$out/platform.txt"
df "$sd" >> "$out/platform.txt" 2>&1 || :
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
        echo 'Patch targets reviewed for this image (see hmi-jxe-references.txt):'
    else
        echo 'HMI reference match unavailable. Confirm targets from the exported JXE offline.'
        echo 'Expected OEM patch targets:'
    fi
    while IFS='|' read -r class role; do
        echo "$class  $role"
    done < "$sd/pcm4-firmware/hmi-class-targets.txt"
}

# Version: only the train and main-unit lines of the RCC version table (the
# rest can carry unit serials), plus the application image's build labels.
report_version() {
    table=/net/rcc/dev/shmem/version.txt
    if [ -f "$table" ]; then
        sed -n -e '/Current train/p' -e '/MainUnit version/p' "$table"
    else
        echo "RCC version table unavailable"
    fi
    for file in /etc/project.txt /mnt/app/img_ver.txt; do
        [ -f "$file" ] && echo "$file: $(sed -n 1p "$file")"
    done
    for file in /mnt/app/version_info.txt /mnt/app/build_parameters.txt \
                /mnt/app/eso/hmi/lsd/version.txt /mnt/app/eso/hmi/version.properties; do
        [ -f "$file" ] || continue
        echo "--- $file"
        cat "$file"
    done
}
report_version > "$out/version.txt" 2>&1 || :
sed -n -e '/Current train/p' -e '/MainUnit version/p' "$out/version.txt"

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

# Libraries and configuration the current wireless stack (A17) loads: GPS
# string helper, PCM4 AAC decoder, mDNS, screen, DIO and iAP2 configuration.
collect optional libutil.so /mnt/app/eso/lib/libutil.so /eso/lib/libutil.so
# iAP2 stack. While r5 wired turn-by-turn has linked mm-ipod to our launcher
# for this boot, the stock copy taken before linking is the real mm-ipod.
collect optional mm-ipod /ramdisk/var/run/pcm4-iap2/mm-ipod.stock /mnt/app/armle/usr/sbin/mm-ipod
collect optional ipod-drvr-iap2.so /mnt/app/armle/lib/dll/ipod-drvr-iap2.so
collect optional libiap2client.so.1 /mnt/app/armle/usr/lib/libiap2client.so.1
collect optional iap2.cfg /mnt/system/etc/mm/iap2.cfg
collect optional libnvmedia_audio.so /mnt/app/root/lib-target/libnvmedia_audio.so
collect optional libdns_sd.so.1 /mnt/app/armle/usr/lib/libdns_sd.so.1 /armle/usr/lib/libdns_sd.so.1 /usr/lib/libdns_sd.so.1
collect optional libscreen.so.1 /mnt/app/armle/usr/lib/libscreen.so.1 /armle/usr/lib/libscreen.so.1 /usr/lib/libscreen.so.1
collect optional dio_manager.json /etc/eso/production/dio_manager.json /mnt/system/etc/eso/production/dio_manager.json /mnt/app/eso/production/dio_manager.json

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
echo "Named files done. Copying the porting set."

# Porting set: stock code and configuration, mirrored under tree/ with the
# absolute path kept. Never: /mnt/persist, our own installs, hotspot or
# account secrets, dumps, HMI artwork, fonts, navigation or speech data.
skip_entry() {
    case $1 in
        /mnt/persist*|/mnt/app/root/pcm4-*|*/pcm4-wireless*|*/pcm4-projection*|*/pcm4-backup-*) return 0 ;;
        */passwd|*/shadow|*/group|*/.ssh|*/ssh|*/uaputl*.cfg|*/wpa_*|*/hostapd*|*.pem|*.key|*.p12|*.pfx|*/keys|*/certs) return 0 ;;
        */var/dumps|*/dumps|*/eso/lib/icu.iso|/mnt/app/armle/webkit) return 0 ;;
        # The running kernel cannot be read back; its name and size are in the inventory.
        /proc/boot/procnto*) return 0 ;;
        /mnt/app/eso/hmi/lsd/images|/mnt/app/eso/hmi/lsd/SpellerCharacterSets|/mnt/app/eso/hmi/lsd/DSITracer*|*/lsd/jars/pcm4-*) return 0 ;;
    esac
    return 1
}

tree_files=0
tree_failed=0
last_dir=
copy_tree_file() {
    rel=${1#/}
    dir=${rel%/*}
    if [ "$dir" != "$last_dir" ]; then
        mkdir -p "$out/tree/$dir" || return 1
        last_dir=$dir
    fi
    cp "$1" "$out/tree/$rel" &&
        tree_hash=$("$verify" "$out/tree/$rel") &&
        [ "${#tree_hash}" -eq 64 ] &&
        "$verify" "$1" "$tree_hash" > /dev/null 2>&1
}

mirror() {
    [ -d "$1" ] || { echo "MISSING (optional)  tree$1" >> "$out/sources.txt"; return 0; }
    queue=$out/.queue
    echo "$1" > "$queue"
    line=1
    while :; do
        current=$(sed -n "${line}p" "$queue")
        [ -n "$current" ] || break
        line=$((line + 1))
        for entry in "$current"/* "$current"/.[!.]*; do
            if [ -h "$entry" ]; then
                skip_entry "$entry" || ls -l "$entry" >> "$out/tree-symlinks.txt" 2>&1 || :
                continue
            fi
            [ -e "$entry" ] || continue
            skip_entry "$entry" && continue
            if [ -d "$entry" ]; then
                echo "$entry" >> "$queue"
            elif [ -f "$entry" ]; then
                if copy_tree_file "$entry"; then
                    echo "$tree_hash  tree$entry" >> "$out/SHA256SUMS"
                    tree_files=$((tree_files + 1))
                else
                    rm -f "$out/tree${entry}"
                    echo "COPY FAILED  tree$entry" >> "$out/tree-failures.txt"
                    tree_failed=$((tree_failed + 1))
                fi
            fi
        done
    done
    rm -f "$queue"
    echo "tree  $1" >> "$out/sources.txt"
    echo "Copied $1 ($tree_files files so far)"
}

mirror /mnt/app/eso/bin
mirror /mnt/app/eso/lib
mirror /mnt/app/eso/production
mirror /mnt/app/eso/hmi/lsd
mirror /mnt/app/armle
mirror /mnt/app/root/lib-target
mirror /mnt/app/root/bin-target
mirror /mnt/app/var/FwImage
mirror /mnt/system/etc
mirror /etc/eso
mirror /proc/boot

# Names and sizes only, for the rest of the image. No /mnt/persist.
for area in /mnt/app /mnt/system/etc /proc/boot /ifs /etc; do
    name=$(echo "$area" | sed -e 's|^/||' -e 's|/|-|g')
    ls -lR "$area" > "$out/inventory-$name.txt" 2>&1 || :
done
# Running services: executable names only (pidin's default view has no
# arguments; the HMI command line carries the VIN and must not be exported).
pidin 2>/dev/null | awk 'NR > 1 && $3 != "" && !seen[$3]++ { print $3 }' > "$out/processes.txt" || :
"$tools" ports > "$out/ports.txt" 2>&1 || :

{
    echo "porting set files: $tree_files"
    echo "porting set copy failures: $tree_failed"
    for name in rdiserver exlap_plugin; do
        if [ -f "/mnt/app/eso/bin/apps/$name" ]; then echo "$name: present"; else echo "$name: absent"; fi
    done
    if awk '/rdiserver/ { found = 1 } END { exit !found }' "$out/processes.txt" 2>/dev/null; then
        echo "rdiserver running: yes"
    else
        echo "rdiserver running: no"
    fi
} > "$out/porting-summary.txt"
cat "$out/porting-summary.txt"
if [ "$tree_failed" -ne 0 ]; then status=2; fi

sync || :
cat "$out/sources.txt"
if [ "$status" -eq 0 ]; then
    echo 'COMPLETE' > "$out/result.txt"
    echo "Export complete: $out"
else
    echo 'INCOMPLETE' > "$out/result.txt"
    echo "Export incomplete. Keep the files and see sources.txt and tree-failures.txt: $out"
fi
exit "$status"
