#!/bin/sh
# Wired iAP2 alignment (CN A18) and vehicle data services (CN A19).
#
# Wired CarPlay is stock mm-ipod + ipod-drvr-iap2.so, which reads
# /etc/mm/iap2.cfg each time a phone is plugged in. For this boot only, this
# script lays a process-manager link (ln -sP, not stored on flash) over that
# path. The link points to a RAM copy of the stock file with:
#   - [vehicle] enabled (engine type, range, outside temperature, range warning);
#   - PASCD added to [location] types (vehicle speed for dead reckoning);
#   - when wireless CarPlay is active: [bluetooth] (the unit address) and
#     [WiFi] carplay=yes plus the hotspot credentials, so a wired iPhone is
#     offered wireless CarPlay on the same car.
# pcm4-iap2-vehicle then sends the HMI's vehicle snapshot through libiap2client.
#
# Rebooting restores the stock file. Kill switches in /mnt/persist/pcm4-wireless:
#   iap2-align.disabled          no overlay at all
#   iap2-wireless-offer.disabled overlay without [bluetooth]/[WiFi]
#   iap2-vehicle.disabled        overlay, but no helper
#   car-name.disabled            keep the stock accessory name (both links)
#
# Car name (A21 r2): the PCM Bluetooth name exactly as set in the PCM. The HMI
# add-on writes it to /tmp/pcm4-bt-name (used when it is one printable line of
# at most 32 bytes without quotes or backslashes). Only while it is still the
# factory name ("PORSCHE BT " and four letters or digits, any case) is the
# model family added: "PORSCHE BT 1234 - Macan". The family is the first word
# of /tmp/pcm4-car-model (the HMI's model from the PCM coding) if it is one of
# 911, Cayman, Boxster, Macan, Cayenne, Panamera; never a variant. A renamed
# Bluetooth name is used as set, without a suffix. No valid Bluetooth name:
# "Porsche PCM <last four hex digits of the unit Bluetooth address>", with
# " - <family>" by the same rule. No family, or over 32 bytes: no suffix (the
# Bluetooth name is never cut). The Bluetooth name and the family are kept in
# the state directory (car-name-bt.last, car-family) so a connection before
# the HMI has written them names the car the same. r7's model cache and A20's
# plain-name cache are not read; car-name-bt is still accepted (a no-op).
# "pcm4ac-iap2-align.sh name [WAIT]" prints the name; "name-source" prints its
# source (factory+family, factory, custom, fallback+family, fallback, off)
# and length. The name itself is never logged.
# If the iPhone rejects the identification (IdentificationRejected or
# "Exhausted Identify attempts" in /dev/shmem/iap2.log), the link is removed and
# iap2-align.rejected is written. Delete it to try again.
#
# A19 additions (docs/VEHICLE_DATA_PROTOCOL.md):
#   - [eap] protocol=local.pcm4.vdata, so a phone app can open an External
#     Accessory session on the cable; pcm4-vdata serves it (and TCP 28510 on
#     the CarPlay Wi-Fi). Kill switches: iap2-eap.disabled, vdata.disabled.
#   - PAGCD,PAACD in [location] types (gyro / accelerometer from the car's ESC)
#     only when iap2-motion.enabled exists; its optional lines signs=+++,
#     yaw=deg|rad, acc=ms2|g set the axis mapping (unverified on the car).
#   - Staged fallback: a rejection while an A19 item was in the overlay writes
#     iap2-a19.rejected (next boot: the A18 overlay); a rejection without them
#     writes iap2-align.rejected as before.
#   - pcm4-exlap-probe looks once per boot (180 s after start) at the stock
#     EXLAP server, read-only; exlap-probe.disabled skips it.
#
# A21 keeper ("start" runs it once per boot, in the background, as root):
#   - CarPlay settings page switches: the HMI may not write /mnt/persist, so it
#     writes /tmp/pcm4-flags-request (lines vehicle=0|1, eap=0|1, motion=0|1,
#     zoom=0|1, tbt=0|1); the keeper sets vehicle-wireless.disabled,
#     iap2-eap-wireless.enabled, iap2-motion.disabled, cluster-zoom.disabled
#     and cluster-tbt.disabled accordingly, deletes the request and publishes
#     the truth in /tmp/pcm4-flags-state. Changes apply at the next connection;
#     zoom (A21 r3 cluster map zoom, read by the HMI's ClusterZoom) at the next
#     zoom step; tbt (A21 r4 cluster turn-by-turn, read by the HMI's
#     ClusterTbt) within a few seconds.
#     0.7.9: wait=1|5|10|15 (Wireless start wait, seconds the phone must be on
#     the car Wi-Fi before CarPlay starts) writes wifi-settle.conf
#     (seconds=N; the default removes it: 1 s from 0.8.5-rc2, 15 s before);
#     the daemon reads it when its next hold begins. The state file gains wait=N.
#     0.7.18: navwait=3|5|10|20 (Navigation start wait, seconds the stock HMI
#     start-up waits for navigation) writes nav-wait.conf (ms=N000; 20, the
#     default, removes it); lsd.sh passes it to the HMI as
#     -DWAIT_FOR_MAP_AVAILABLE at the next start. The state file gains navwait=N.
#     0.8.4: aggr=0|1 (Wi-Fi video bundling, off by default) creates or removes
#     wifi-video-aggr.enabled; pcm4ac-start-ap.sh reads it at the next hotspot
#     start. The state file gains aggr=N.
#     0.8.5: early=0|1 (CarPlay before navigation, off by default) creates or
#     removes startup-before-navi.enabled; lsd.sh reads it at the next PCM
#     start. The state file gains early=N.
#     Spatial audio (5.1 buffered media, off by default): spatial=0|1 creates
#     or removes spatial-audio.enabled, which the receiver hook reads at the
#     next CarPlay session. Taken only where this package's region.conf says
#     spatial_audio=on (a firmware whose receiver seams are verified); the
#     state file gains spatial=N and spatialok=0|1 (what the page may offer).
#   - Motion calibration: /tmp/pcm4-motion-calibration (from the HMI; small,
#     numbers only) is kept in motion-calibration; at boot the kept file is
#     copied back to /tmp before the HMI looks for it.
#   - Car name for the running wireless daemon: the current name in
#     $ram/car-name (CP_CAR_NAME_FILE), so a rename reaches the phone at its
#     next identification without a restart. Only its length is logged.
#   - pcm4-vdata also listens on $ram/vdata.sock for the daemon's wireless
#     External Accessory sessions (iap2-eap-wireless.enabled) and serves the
#     web dashboard on its TCP port.
#
# r5 wired add-on (docs/REGION_PORTING.md): "start" lays a second
# process-manager link, from /mnt/app/armle/usr/sbin/mm-ipod to
# $root/pcm4-mm-ipod, over a RAM copy of the stock mm-ipod (mm-ipod.stock,
# the known size). At each plug-in the launcher execs that copy with the same
# arguments, preloading libpcm4-iap2-rgd.so: wired route guidance (always
# forwarded; the HMI applies the tbt switch) and, from 0.8.2, 0x4E0E (the
# phone's Bluetooth address to $ram/usb-phone for the daemon's unplug dial).
# Anything unexpected: stock mm-ipod. Rejections, two steps, kept by the
# keeper: iap2-rgd.rejected (route guidance off; copied to $dir/rgd.rejected
# at boot so the preload starts without it), iap2-usbid.rejected (no preload,
# no link). Delete either to retry. Kill switch: iap2-rgd.disabled (no link).
set -u
umask 022
export PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin:/mnt/app/armle/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin:${PATH:-}
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
root=$prefix/mnt/app/root/pcm4-wireless
state=$prefix/mnt/persist/pcm4-wireless
ram=$prefix/ramdisk/var/run/pcm4-wireless
dir=$prefix/ramdisk/var/run/pcm4-iap2
target=${PCM4_IAP2_CFG:-$prefix/etc/mm/iap2.cfg}
driver_log=${PCM4_IAP2_LOG:-$prefix/dev/shmem/iap2.log}
link_cmd=${PCM4_IAP2_LINK:-ln -sP}
overlay=$dir/iap2.cfg
saved=$dir/iap2.stock.cfg
offer_wait=${PCM4_IAP2_OFFER_WAIT:-180}
guard_period=${PCM4_IAP2_GUARD_PERIOD:-10}
hmi_name=$prefix/tmp/pcm4-bt-name
flags_request=$prefix/tmp/pcm4-flags-request
flags_state=$prefix/tmp/pcm4-flags-state
cal_tmp=$prefix/tmp/pcm4-motion-calibration
cal_saved=$prefix/tmp/pcm4-motion-calibration.saved
cal_state=$state/motion-calibration
car_name_file=$ram/car-name
keeper_period=${PCM4_KEEPER_PERIOD:-5}
name_cache=$state/car-name-bt.last
hmi_model=$prefix/tmp/pcm4-car-model
family_cache=$state/car-family
mm_ipod=${PCM4_MM_IPOD:-$prefix/mnt/app/armle/usr/sbin/mm-ipod}
launcher=$root/pcm4-mm-ipod
rgd_lib=$root/libpcm4-iap2-rgd.so

say() { echo "iap2-align: $*"; }

# A19 options, decided once per boot.
eap_on=0
motion_on=0
[ -f "$state/iap2-a19.rejected" ] || {
    [ -f "$state/iap2-eap.disabled" ] || [ -f "$state/vdata.disabled" ] || eap_on=1
    [ ! -f "$state/iap2-motion.enabled" ] || [ -f "$state/iap2-motion.rejected" ] || motion_on=1
}
export EAP=$eap_on MOTION=$motion_on

# Motion mapping from iap2-motion.enabled for the helpers (env CP_MOTION_*).
motion_env() {
    [ "$motion_on" = 1 ] || return 0
    f=$state/iap2-motion.enabled
    v=$(sed -n 's/^signs=\([+-][+-][+-]\)$/\1/p' "$f" 2>/dev/null | sed -n 1p)
    [ -z "$v" ] || export CP_MOTION_SIGNS="$v"
    v=$(sed -n -e 's/^yaw=deg$/deg/p' -e 's/^yaw=rad$/rad/p' "$f" 2>/dev/null | sed -n 1p)
    [ -z "$v" ] || export CP_MOTION_YAW_UNIT="$v"
    v=$(sed -n -e 's/^acc=ms2$/ms2/p' -e 's/^acc=g$/g/p' "$f" 2>/dev/null | sed -n 1p)
    [ -z "$v" ] || export CP_MOTION_ACC_UNIT="$v"
    export IAP2_VEHICLE_MOTION=1
}

# Data server and probe run whatever happens to the overlay (Wi-Fi needs no overlay).
start_services() {
    if [ -x "$root/pcm4-vdata" ] && [ ! -f "$state/vdata.disabled" ]; then
        eap=local.pcm4.vdata
        [ "$eap_on" = 1 ] || eap=off
        mkdir -p "$ram" 2>/dev/null
        "$root/pcm4-vdata" --state "$state" --eap "$eap" --unix "$ram/vdata.sock" --log "$dir/vdata.log" \
            </dev/null >/dev/null 2>&1 &
        say "vehicle data server started (cable session: $eap_on)"
    fi
    if [ -x "$root/pcm4-exlap-probe" ] && [ ! -f "$state/exlap-probe.disabled" ]; then
        "$root/pcm4-exlap-probe" --delay 180 --log "$ram/exlap-probe.log" </dev/null >/dev/null 2>&1 &
        say "EXLAP probe scheduled (180 s)"
    fi
}

# True only while the path resolves to our file: reading the real stock file
# can never give the overlay's content, so rm can only remove our link.
# The unit has no cmp, printf or tr: awk compares.
same_file() {
    [ -f "$1" ] && [ -f "$2" ] || return 1
    awk 'NR == FNR { a[FNR] = $0; n = FNR; next }
         { if (!(FNR in a) || a[FNR] != $0) exit 1; m = FNR }
         END { exit (m == n) ? 0 : 1 }' "$1" "$2" 2>/dev/null
}
overlaid() { [ -s "$overlay" ] && same_file "$target" "$overlay"; }

remove_overlay() {
    if overlaid; then
        rm -f "$target" 2>/dev/null || :
        if overlaid; then
            say "could not remove the overlay link; restart PCM to restore the stock file"
            return 1
        fi
        say "overlay removed; stock $target restored for the next plug-in"
    fi
    return 0
}

# Safe characters for config values copied from unit.env.
plain() {
    case "$1" in
        ''|*'
'*) return 1 ;;
    esac
    return 0
}

# A name goes into JSON and iap2.cfg: one line, no quotes, backslashes or
# control characters, at most 128 bytes.
valid_name() {
    [ -n "$1" ] && [ "${#1}" -le 128 ] || return 1
    case "$1" in -*|*'"'*|*'\'*|*'
'*) return 1 ;; esac
    echo "$1" | awk '{ for (i = 1; i <= length($0); i++) { c = substr($0, i, 1); if (c < " " || c == "\177") exit 1 } }'

}

first_line() { [ -f "$1" ] && [ ! -L "$1" ] && sed -n 1p "$1"; }

mac_id() {
    mac=$(sed -n "s/^export CP_BT_MAC='\([0-9A-Fa-f:]*\)'\$/\1/p" "$state/unit.env" 2>/dev/null | sed -n 1p)
    case "$mac" in
        [0-9A-Fa-f][0-9A-Fa-f]:??:??:??:[0-9A-Fa-f][0-9A-Fa-f]:[0-9A-Fa-f][0-9A-Fa-f])
            echo "$mac" | awk -F: '{ print toupper($5 $6) }' ;;
    esac
}

# At most 32 bytes (awk counts bytes on the unit and in the C locale).
short_name() { [ "$(echo "$1" | LC_ALL=C awk '{ print length($0) }')" -le 32 ] 2>/dev/null; }

# The PCM Bluetooth name as the car name: valid_name and at most 32 bytes.
bt_name_ok() { valid_name "$1" && short_name "$1"; }

# Model family: the first word of the HMI model if it is a known family.
family_of() {
    f=$(echo "$1" | sed -n 1p | awk '{ print $1 }')
    case "$f" in 911|Cayman|Boxster|Macan|Cayenne|Panamera) echo "$f" ;; esac
}

# The factory Bluetooth name: "PORSCHE BT " and four letters or digits.
factory_bt() {
    case "$1" in
        [Pp][Oo][Rr][Ss][Cc][Hh][Ee]' '[Bb][Tt]' '[0-9A-Za-z][0-9A-Za-z][0-9A-Za-z][0-9A-Za-z]) return 0 ;;
    esac
    return 1
}

keep_line() {
    if [ "$(first_line "$1" 2>/dev/null)" != "$2" ]; then
        { echo "$2" > "$1.new" && mv -f "$1.new" "$1"; } 2>/dev/null || rm -f "$1.new" 2>/dev/null
    fi
}

# Prints the car name, or nothing to keep the stock name; name_src tells where
# it came from. $1: seconds to wait for the HMI's Bluetooth name when nothing
# is kept yet (first boot). Read again at every call, so a Bluetooth rename or
# a model change reaches the phone at its next connection.
resolve_name() {
    name_src=off
    [ ! -f "$state/car-name.disabled" ] || return 0
    name_waited=0
    while :; do
        base=$(first_line "$hmi_name" 2>/dev/null) || base=
        if bt_name_ok "$base"; then
            keep_line "$name_cache" "$base"
            break
        fi
        base=$(first_line "$name_cache" 2>/dev/null) || base=
        bt_name_ok "$base" && break
        base=
        [ "$name_waited" -lt "${1:-0}" ] || break
        sleep 2
        name_waited=$((name_waited + 2))
    done
    if [ -n "$base" ]; then
        name_src=factory
        if ! factory_bt "$base"; then
            name_src=custom
            echo "$base"
            return 0
        fi
    else
        id=$(mac_id)
        [ -n "$id" ] || { name_src=off; return 0; }
        base="Porsche PCM $id"
        name_src=fallback
    fi
    family=$(family_of "$(first_line "$hmi_model" 2>/dev/null)")
    if [ -n "$family" ]; then
        keep_line "$family_cache" "$family"
    else
        family=$(family_of "$(first_line "$family_cache" 2>/dev/null)")
    fi
    if [ -n "$family" ] && short_name "$base - $family"; then
        name_src=$name_src+family
        echo "$base - $family"
    else
        echo "$base"
    fi
    return 0
}

generate() {
    out=$1
    offer=$2
    OFFER=$offer awk '
        function flush_sections() {
            print "[vehicle]"
            print "enable=yes"
            print "infoid=1235"
            print "infoname=Vehicle Information"
            print "engine=" ENVIRON["ENGINE"]
            print "statusid=1236"
            print "statusname=Vehicle Status"
            print "statustypes=range,outsidetemp,rangewarn"
            if (ENVIRON["OFFER"] == "1") {
                print "[bluetooth]"
                print "enable=yes"
                print "id=1237"
                print "name=Bluetooth"
                print "mac=" ENVIRON["CP_BT_MAC"]
                print "[WiFi]"
                print "enable=yes"
                print "id=1238"
                print "name=WiFi"
                print "carplay=yes"
                print "SSID=" ENVIRON["CP_SSID"]
                print "Passphrase=" ENVIRON["CP_PASSPHRASE"]
                print "SecurityType=WPA2 Personal"
                print "Channel=" ENVIRON["CP_CHANNEL"]
            }
        }
        { sub(/\r$/, "") }
        /^[ \t]*\[/ {
            s = $0
            gsub(/[ \t\[\]]/, "", s)
            skip = (s == "vehicle" || s == "bluetooth" || s == "WiFi")
            loc = (s == "location")
            acc = (s == "accessory")
            eapsec = (s == "eap")
            if (skip) next
        }
        skip { next }
        acc && ENVIRON["CAR_NAME"] != "" && /^[ \t]*name[ \t]*=/ {
            print "name=" ENVIRON["CAR_NAME"]
            next
        }
        loc && /^[ \t]*types[ \t]*=/ {
            if ($0 !~ /PASCD/) $0 = $0 ",PASCD"
            if (ENVIRON["MOTION"] == "1") {
                if ($0 !~ /PAGCD/) $0 = $0 ",PAGCD"
                if ($0 !~ /PAACD/) $0 = $0 ",PAACD"
            }
            pascd = 1
        }
        eapsec && /^[ \t]*protocol[ \t]*=[ \t]*local\.pcm4\.vdata/ { next }
        eapsec && !eapdone && ENVIRON["EAP"] == "1" && /^[ \t]*protocol[ \t]*=/ {
            print
            print "protocol=local.pcm4.vdata,match::0"
            eapdone = 1
            next
        }
        { print }
        END {
            flush_sections()
            if (!pascd) print "; pcm4: no [location] types line, PASCD not added"
            if (ENVIRON["EAP"] == "1" && !eapdone) print "; pcm4: no [eap] protocol line, local.pcm4.vdata not added"
        }
    ' "$saved" > "$out" || return 1
    grep -q '^\[accessory\]' "$out" && grep -q '^\[transport\]' "$out" &&
        grep -q '^\[vehicle\]' "$out" && grep -q '^engine=.' "$out" || return 1
    if [ -n "${CAR_NAME:-}" ]; then
        grep -F -x -q "name=$CAR_NAME" "$out" || return 1
    fi
    if [ "$MOTION" = 1 ] && grep -q '^; pcm4: no \[location\]' "$out"; then :; elif [ "$MOTION" = 1 ]; then
        grep -q '^[ \t]*types[ \t]*=.*PAGCD.*PAACD' "$out" || return 1
    fi
    if [ "$offer" = 1 ]; then
        for key in carplay=yes 'mac=.' 'SSID=.' 'Passphrase=.' 'Channel=.'; do
            grep -q "^$key" "$out" || return 1
        done
    fi
    chmod 644 "$out"
}

install_overlay() {
    generate "$overlay.new" "$1" || { rm -f "$overlay.new"; say "generated config failed validation"; return 1; }
    mv -f "$overlay.new" "$overlay" || return 1
    if ! overlaid; then
        $link_cmd "$overlay" "$target" 2>/dev/null || { say "link over $target failed"; return 1; }
    fi
    overlaid || { say "link made but $target does not read back as the overlay"; return 1; }
}

# $1: 1 to include the wireless offer (credentials from unit.env).
apply_overlay() {
    if [ "$1" = 1 ]; then
        (
            set -a
            . "$state/unit.env"
            plain "${CP_BT_MAC:-}" && plain "${CP_SSID:-}" && plain "${CP_PASSPHRASE:-}" &&
                plain "${CP_CHANNEL:-}" || exit 1
            install_overlay 1
        )
    else
        install_overlay 0
    fi
}

offer_ready() {
    [ -f "$ram/active" ] && [ ! -f "$state/resetting" ] &&
        [ -f "$ram/runtime.log" ] &&
        grep -q 'accessory identity verified' "$ram/runtime.log" 2>/dev/null &&
        [ -r "$state/unit.env" ]
}

rejections() {
    [ -f "$driver_log" ] || { echo 0; return; }
    n=$(grep -c -E 'IdentificationRejected|Exhausted Identify' "$driver_log" 2>/dev/null) || :
    echo "${n:-0}"
}

log_size() {
    if [ -f "$driver_log" ]; then wc -c < "$driver_log" | awk '{ print $1 + 0 }'; else echo 0; fi
}

# ---------------- r5 wired turn-by-turn ----------------

# True only while the mm-ipod path reads as our launcher (byte compare by the launcher).
rgd_overlaid() { [ -x "$launcher" ] && "$launcher" --pcm4-same "$mm_ipod" "$launcher" 2>/dev/null; }

rgd_remove() {
    if rgd_overlaid; then
        rm -f "$mm_ipod" 2>/dev/null || :
        rgd_overlaid && { say "wired turn-by-turn: could not remove the mm-ipod link; restart PCM"; return 1; }
        say "wired turn-by-turn: mm-ipod link removed (stock at the next plug-in)"
    fi
    return 0
}

rgd_live=0
rgd_setup() {
    [ -x "$launcher" ] && [ -f "$rgd_lib" ] || return 0
    if [ -f "$state/iap2-rgd.disabled" ]; then
        say "wired add-on: disabled by iap2-rgd.disabled"; return 0
    fi
    if [ -f "$state/iap2-usbid.rejected" ]; then
        say "wired add-on: skipped, the iPhone rejected it earlier (delete iap2-usbid.rejected to retry)"; return 0
    fi
    if ! rgd_overlaid; then
        [ -f "$mm_ipod" ] || { say "wired add-on: no $mm_ipod"; return 0; }
        { cp "$mm_ipod" "$dir/mm-ipod.stock.new" && chmod 755 "$dir/mm-ipod.stock.new" &&
            mv -f "$dir/mm-ipod.stock.new" "$dir/mm-ipod.stock"; } 2>/dev/null ||
            { rm -f "$dir/mm-ipod.stock.new" 2>/dev/null; say "wired add-on: cannot copy mm-ipod"; return 0; }
    fi
    "$launcher" --pcm4-check "$dir/mm-ipod.stock" >/dev/null 2>&1 || {
        say "wired add-on: mm-ipod is not the known size; stock"
        rgd_remove
        rm -f "$dir/mm-ipod.stock" 2>/dev/null
        return 0
    }
    mkdir -p "$ram" 2>/dev/null
    route=on
    if [ -f "$state/iap2-rgd.rejected" ]; then
        cat "$state/iap2-rgd.rejected" > "$dir/rgd.rejected" 2>/dev/null
        route="off (iap2-rgd.rejected; delete it to retry)"
    fi
    if ! rgd_overlaid; then
        $link_cmd "$launcher" "$mm_ipod" 2>/dev/null || { say "wired add-on: link over $mm_ipod failed"; return 0; }
    fi
    rgd_overlaid || { say "wired add-on: link made but $mm_ipod does not read back as the launcher"; rgd_remove; return 0; }
    rgd_live=1
    say "wired add-on: mm-ipod launcher active (route guidance $route, USB phone address on, next plug-in)"
}

# Keeper: a rejection is kept for later boots.
rgd_keep() {
    [ -f "$dir/mm-ipod.stock" ] || return 0
    if [ -f "$dir/rgd.rejected" ] && [ ! -f "$state/iap2-rgd.rejected" ]; then
        cat "$dir/rgd.rejected" > "$state/iap2-rgd.rejected" 2>/dev/null &&
            say "wired add-on: the iPhone rejected the route guidance component; off from now on (iap2-rgd.rejected)"
    fi
    if [ -f "$dir/usbid.rejected" ] && [ ! -f "$state/iap2-usbid.rejected" ]; then
        cat "$dir/usbid.rejected" > "$state/iap2-usbid.rejected" 2>/dev/null &&
            say "wired add-on: the iPhone rejected 0x4E0E too; stock mm-ipod from now on (iap2-usbid.rejected)"
    fi
}

# Rejection markers the preload has written so far.
rgd_marks() {
    _m=0
    [ ! -f "$dir/rgd.rejected" ] || _m=$((_m + 1))
    [ ! -f "$dir/usbid.rejected" ] || _m=$((_m + 1))
    echo $_m
}

# ---------------- A21 keeper ----------------

# A small text file of plain lines (letters, digits, space, . _ = + -), at most
# 512 bytes and 16 lines, not a link: what the HMI may hand over for flash.
small_text() {
    [ -f "$1" ] && [ ! -L "$1" ] && [ -s "$1" ] || return 1
    awk 'length($0) > 80 || $0 !~ /^[A-Za-z0-9 ._=+-]*$/ { bad = 1 }
         { n++; size += length($0) + 1 }
         END { exit (bad || n > 16 || size > 512) ? 1 : 0 }' "$1" 2>/dev/null
}

# Copies $1 to $2 through $2.new unless they already match.
copy_if_changed() {
    same_file "$1" "$2" && return 1
    { cat "$1" > "$2.new" && mv -f "$2.new" "$2"; } 2>/dev/null || { rm -f "$2.new" 2>/dev/null; return 1; }
}

# One request line: key=0|1 -> the flag file. $1 key, $2 flag, $3 value that creates the flag.
apply_flag() {
    v=$(sed -n "s/^$1=\([01]\)\$/\1/p" "$flags_request" 2>/dev/null | sed -n '$p')
    [ -n "$v" ] || return 0
    if [ "$v" = "$3" ]; then
        [ -f "$state/$2" ] || { : > "$state/$2" 2>/dev/null && say "setting $1=$v: $2 created"; }
    else
        [ ! -f "$state/$2" ] || { rm -f "$state/$2" 2>/dev/null && say "setting $1=$v: $2 removed"; }
    fi
}

# Spatial audio is offered only by a package built for a verified firmware.
spatial_ok() {
    [ -n "$(sed -n 's/^spatial_audio=on$/1/p' "$root/region.conf" 2>/dev/null | sed -n '1p')" ]
}

apply_spatial() {
    v=$(sed -n 's/^spatial=\([01]\)$/\1/p' "$flags_request" 2>/dev/null | sed -n '$p')
    [ -n "$v" ] || return 0
    if [ "$v" = 1 ] && ! spatial_ok; then
        say "setting spatial=1 refused: not enabled for this firmware"
        return 0
    fi
    apply_flag spatial spatial-audio.enabled 1
}

# 0.7.9: wait=1|5|10|15 -> wifi-settle.conf. 0.8.5-rc2: 1 = default = no file
# (15 before); a kept seconds=1 file still reads as 1.
apply_wait() {
    v=$(sed -n 's/^wait=\([0-9][0-9]*\)$/\1/p' "$flags_request" 2>/dev/null | sed -n '$p')
    case $v in
    5|10|15)
        [ "$(settle_wait)" = "$v" ] && [ -f "$state/wifi-settle.conf" ] && return 0
        { echo "seconds=$v" > "$state/wifi-settle.conf.new" &&
            mv -f "$state/wifi-settle.conf.new" "$state/wifi-settle.conf"; } 2>/dev/null &&
            say "setting wait=$v: wifi-settle.conf written" ;;
    1)
        [ ! -f "$state/wifi-settle.conf" ] ||
            { rm -f "$state/wifi-settle.conf" 2>/dev/null && say "setting wait=1: wifi-settle.conf removed"; } ;;
    esac
}

# 0.7.18: navwait=3|5|10|20 -> nav-wait.conf (20 = stock = no file).
apply_navwait() {
    v=$(sed -n 's/^navwait=\([0-9][0-9]*\)$/\1/p' "$flags_request" 2>/dev/null | sed -n '$p')
    case $v in
    3|5|10)
        [ "$(nav_wait)" = "$v" ] && return 0
        { echo "ms=${v}000" > "$state/nav-wait.conf.new" &&
            mv -f "$state/nav-wait.conf.new" "$state/nav-wait.conf"; } 2>/dev/null &&
            say "setting navwait=$v: nav-wait.conf written" ;;
    20)
        [ ! -f "$state/nav-wait.conf" ] ||
            { rm -f "$state/nav-wait.conf" 2>/dev/null && say "setting navwait=20: nav-wait.conf removed"; } ;;
    esac
}

# The navigation wait lsd.sh will pass at the next start: 3, 5 or 10 from
# nav-wait.conf, else 20 (stock).
nav_wait() {
    w=$(sed -n 's/^ms=\([0-9][0-9]*\)000$/\1/p' "$state/nav-wait.conf" 2>/dev/null | sed -n '$p')
    case $w in 3|5|10) echo "$w" ;; *) echo 20 ;; esac
}

# The wait the daemon will use: 5, 10 or 15 from wifi-settle.conf, else 1
# (0.8.5-rc2 default; a seconds=1 file is 1 too).
settle_wait() {
    w=$(sed -n 's/^seconds=\([0-9][0-9]*\)$/\1/p' "$state/wifi-settle.conf" 2>/dev/null | sed -n '$p')
    case $w in 5|10|15) echo "$w" ;; *) echo 1 ;; esac
}

flag_state() {
    v=1; [ ! -f "$state/vehicle-wireless.disabled" ] || v=0
    e=0; [ ! -f "$state/iap2-eap-wireless.enabled" ] || e=1
    m=1; [ ! -f "$state/iap2-motion.disabled" ] || m=0
    z=1; [ ! -f "$state/cluster-zoom.disabled" ] || z=0
    t=1; [ ! -f "$state/cluster-tbt.disabled" ] || t=0
    a=0; [ ! -f "$state/wifi-video-aggr.enabled" ] || a=1
    b=0; [ ! -f "$state/startup-before-navi.enabled" ] || b=1
    echo "vehicle=$v"
    echo "eap=$e"
    echo "motion=$m"
    echo "zoom=$z"
    echo "tbt=$t"
    echo "aggr=$a"
    echo "early=$b"
    echo "wait=$(settle_wait)"
    echo "navwait=$(nav_wait)"
    so=0; ! spatial_ok || so=1
    sp=0; [ "$so" = 0 ] || [ ! -f "$state/spatial-audio.enabled" ] || sp=1
    echo "spatial=$sp"
    echo "spatialok=$so"
}

keep_once() {
    if [ -f "$flags_request" ] && [ ! -L "$flags_request" ] && small_text "$flags_request"; then
        apply_flag vehicle vehicle-wireless.disabled 0
        apply_flag eap iap2-eap-wireless.enabled 1
        apply_flag motion iap2-motion.disabled 0
        apply_flag zoom cluster-zoom.disabled 0
        apply_flag tbt cluster-tbt.disabled 0
        apply_flag aggr wifi-video-aggr.enabled 1
        apply_flag early startup-before-navi.enabled 1
        apply_wait
        apply_navwait
        apply_spatial
    fi
    [ ! -e "$flags_request" ] || rm -f "$flags_request" 2>/dev/null
    flag_state > "$flags_state.new" 2>/dev/null && mv -f "$flags_state.new" "$flags_state" 2>/dev/null
    rgd_keep
    if small_text "$cal_tmp" && copy_if_changed "$cal_tmp" "$cal_state"; then
        say "motion calibration kept ($(wc -l < "$cal_state" | awk '{ print $1 + 0 }') lines)"
    fi
    name=$(resolve_name 0)
    if [ -z "$name" ]; then
        [ ! -f "$car_name_file" ] || { rm -f "$car_name_file" 2>/dev/null; say "car name for the daemon: stock"; }
    elif [ "$name" != "$(first_line "$car_name_file" 2>/dev/null)" ]; then
        { echo "$name" > "$car_name_file.new" && mv -f "$car_name_file.new" "$car_name_file"; } 2>/dev/null &&
            say "car name for the daemon: ${#name} bytes"
    fi
}

keeper() {
    mkdir -p "$ram" 2>/dev/null
    mkdir "$dir/keeper.lock" 2>/dev/null || return 0          # once per boot
    if small_text "$cal_state"; then
        [ -f "$cal_tmp" ] || { cat "$cal_state" > "$cal_tmp.new" && mv -f "$cal_tmp.new" "$cal_tmp"; } 2>/dev/null
        { cat "$cal_state" > "$cal_saved.new" && mv -f "$cal_saved.new" "$cal_saved"; } 2>/dev/null
        say "motion calibration restored for the HMI"
    fi
    say "keeper started: $(flag_state | awk '{ s = s (NR > 1 ? " " : "") $0 } END { print s }')"
    while :; do
        keep_once
        [ "${PCM4_KEEPER_ONCE:-0}" = 0 ] || return 0
        sleep "$keeper_period"
    done
}

case "${1:-start}" in
    name) resolve_name "${2:-0}"; exit 0 ;;
    name-source) n=$(resolve_name 0); resolve_name 0 >/dev/null; echo "$name_src ${#n}"; exit 0 ;;
    keep) mkdir -p "$dir" 2>/dev/null; keeper; exit 0 ;;
    start)
        mkdir -p "$dir" 2>/dev/null && chmod 755 "$dir" 2>/dev/null
        start_services
        rgd_setup
        [ -f "$state/keeper.disabled" ] || keeper </dev/null &
        ;;
    *) say "usage: $0 start | name [WAIT] | keep"; exit 2 ;;
esac
if [ -f "$state/iap2-align.disabled" ]; then
    say "disabled by iap2-align.disabled"
    exit 0
fi
if [ -f "$state/iap2-align.rejected" ]; then
    say "skipped: the iPhone rejected the aligned identification earlier (delete iap2-align.rejected to retry)"
    exit 0
fi
for tool in awk grep ln sed; do
    command -v "$tool" >/dev/null 2>&1 || { say "skipped: $tool is not available"; exit 0; }
done
case "${ENGINE:=gas}" in gas|diesel|electric|cng|*,*) ;; *) ENGINE=gas ;; esac
export ENGINE
mkdir -p "$dir" && chmod 755 "$dir" || exit 0
CAR_NAME=$(resolve_name 0)
export CAR_NAME
[ -r "$target" ] || { say "skipped: $target is unreadable"; exit 0; }
if ! overlaid; then
    cp "$target" "$saved.new" && mv -f "$saved.new" "$saved" || { say "cannot copy $target"; exit 0; }
fi
grep -q '^\[accessory\]' "$saved" || { say "skipped: $target has no [accessory] section"; exit 0; }
grep -q '^[ \t]*\[vehicle\]' "$saved" && say "stock config already enables [vehicle]; replacing it"

if ! install_overlay 0; then
    remove_overlay
    exit 0
fi
offered=0
say "overlay active: vehicle status, vehicle information (engine=$ENGINE), PASCD (next plug-in)"
eap_added=0
if [ "$EAP" = 1 ] && grep -q '^protocol=local\.pcm4\.vdata,' "$overlay"; then
    eap_added=1
    say "overlay: External Accessory protocol local.pcm4.vdata added"
elif [ "$EAP" = 1 ]; then
    say "overlay: stock config has no [eap] protocol line; cable data channel not offered"
fi
[ "$MOTION" = 0 ] || say "overlay: PAGCD,PAACD added to [location] types (vehicle motion)"
a19_items=$((eap_added + MOTION))
[ -z "$CAR_NAME" ] || say "car name applied (${#CAR_NAME} bytes)"

if [ -x "$root/pcm4-iap2-vehicle" ] && [ ! -f "$state/iap2-vehicle.disabled" ]; then
    ( motion_env; exec "$root/pcm4-iap2-vehicle" --log "$dir/vehicle.log" ) </dev/null >/dev/null 2>&1 &
    say "vehicle helper started"
fi

baseline=$(rejections)
last_size=$(log_size)
waited=0
rgd_seen=$(rgd_marks)
while overlaid; do
    if [ "$offered" = 0 ] && [ "$waited" -le "$offer_wait" ]; then
        if [ -f "$state/iap2-wireless-offer.disabled" ]; then
            say "wireless offer disabled by iap2-wireless-offer.disabled"
            waited=$((offer_wait + 1))
        elif offer_ready; then
            if apply_overlay 1; then
                offered=1
                say "wireless offer added: [bluetooth] and [WiFi] carplay=yes (next plug-in)"
            else
                say "wireless offer not added (credentials unavailable or invalid)"
                install_overlay 0 || { remove_overlay; exit 0; }
                waited=$((offer_wait + 1))
            fi
        elif [ -f "$ram/decided" ] && [ ! -f "$ram/active" ]; then
            say "wired boot: no wireless offer"
            waited=$((offer_wait + 1))
        fi
        waited=$((waited + guard_period))
    fi
    # The Bluetooth name can arrive after the overlay, or be renamed in the PCM.
    name=$(resolve_name 0)
    if [ "$name" != "$CAR_NAME" ]; then
        CAR_NAME=$name
        if apply_overlay "$offered"; then
            say "car name updated (${#CAR_NAME} bytes, next plug-in)"
        else
            remove_overlay
            exit 0
        fi
    fi
    sleep "$guard_period"
    size=$(log_size)
    if [ "$size" -lt "$last_size" ]; then
        baseline=0
    fi
    last_size=$size
    count=$(rejections)
    if [ "$count" -gt "$baseline" ] && [ "$rgd_live" = 1 ]; then
        # The preload writes rgd.rejected (then usbid.rejected) at once when
        # the rejected identification carried its additions; the retry goes
        # out without them.
        marks=$(rgd_marks)
        [ "$marks" -gt "$rgd_seen" ] || { sleep 2; marks=$(rgd_marks); }
        if [ "$marks" -gt "$rgd_seen" ]; then
            rgd_seen=$marks
            say "identification rejected with the wired add-on's additions; the overlay stays"
            rgd_keep
            baseline=$count
        fi
    fi
    if [ "$count" -gt "$baseline" ]; then
        say "the iPhone rejected the aligned identification; returning to the stock config"
        if [ "$a19_items" -gt 0 ]; then
            echo "rejected=$count offered=$offered eap=$eap_added motion=$MOTION" > "$state/iap2-a19.rejected" 2>/dev/null || :
            say "A19 items were in the overlay: next boot tries the A18 overlay (iap2-a19.rejected)"
        else
            echo "rejected=$count offered=$offered" > "$state/iap2-align.rejected" 2>/dev/null || :
        fi
        remove_overlay
        exit 0
    fi
done
say "overlay no longer active"
