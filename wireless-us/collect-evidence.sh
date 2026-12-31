#!/bin/sh
# Copy volatile trial evidence first, then exercise only scratch files.
set -eu
umask 077
card=${0%/*}
prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
run=$prefix/ramdisk/var/run
ram=$run/pcm4-wireless
state=$prefix/mnt/persist/pcm4-wireless
root=$prefix/mnt/app/root/pcm4-wireless
verify=$card/pcm4-verify
. "$card/qnx-tools.sh"

logs=$card/../pcm4ac-kit/logs
name=wireless-evidence-$(card_stamp)-$$
out=$logs/$name
mkdir -p "$logs"
mkdir "$out" || { echo 'Cannot write evidence to SD1. Use Verify SD1 writes.'; exit 1; }
echo "SD1: pcm4ac-kit/logs/$name"

# Region of the card and of the installed payload (package_region.py; switch
# names and firmware train only, no identifiers).
for conf in "$card/region.conf" "$root/region.conf"; do
    [ -f "$conf" ] && [ ! -L "$conf" ] || continue
    echo "== $conf"
    awk '/^[a-z0-9_]+=[A-Za-z0-9_.,+-]*$/ && length($0) <= 120 { print }' "$conf"
done > "$out/region.txt" 2>&1 || :
# Universal card: the profile pcm4-select/select.sh detected for this action
# (its "Region:" line; paths and digests of a refusal are in detected.txt).
detected=$card/../pcm4-select/detected.txt
if [ -f "$detected" ] && [ ! -L "$detected" ]; then
    {
        echo "== detected"
        grep '^Region: ' "$detected" | sed -n 1p
    } >> "$out/region.txt" 2>&1 || :
fi

if [ -f "$ram/runtime.log" ] && [ ! -L "$ram/runtime.log" ]; then
    # Evidence leaves the car: redact phone and unit Bluetooth/Wi-Fi addresses.
    tail -n 1500 "$ram/runtime.log" | awk '
        BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex }
        { gsub(mac, "<redacted>"); print }
    ' > "$out/runtime-tail.txt"
fi
# 0.6.17: runtime.sh rotates the log past 1 MiB; keep the rotated tail too.
if [ -f "$ram/runtime.log.1" ] && [ ! -L "$ram/runtime.log.1" ]; then
    tail -n 1500 "$ram/runtime.log.1" | awk '
        BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex }
        { gsub(mac, "<redacted>"); print }
    ' > "$out/runtime-prev-tail.txt"
fi
# 0.6.3: HMI display state (black-screen evidence). The display watchdog's
# status twice, 10 s apart: a frozen wall_ms with phase waiting-manager-lock or
# reading-context means it is stuck on the stock display manager. Also the
# settings page status, the HMI trace, switches and DB health. No identifiers.
hmi_copy() {
    [ -f "$prefix/tmp/$1" ] && [ ! -L "$prefix/tmp/$1" ] || { echo "-- $1: absent"; return 0; }
    echo "-- $1"
    tail -n "$2" "$prefix/tmp/$1" | grep -E '^[A-Za-z0-9 ._=:,()/<>#+*;!-]*$' | cut -c 1-200
}
{
    echo '== first read'
    hmi_copy pcm4-hmi-health.txt 40
    hmi_copy pcm4ac-page-health 10
    hmi_copy pcm4-flags-state 20
    hmi_copy pcm4-db-health 20
    hmi_copy pcm4-hmi.log 120
    hmi_copy pcm4-db-settings-a 20
    hmi_copy pcm4-db-settings-b 20
    hmi_copy pcm4-boot-audio.log 60
    hmi_copy pcm4-pair-window.log 60
    # 0.6.5: stock start-up / last mode / display manager lines, if logged.
    echo '-- system log: start-up, last mode, display manager'
    if command -v sloginfo >/dev/null 2>&1; then
        sloginfo -t 2>/dev/null |
            grep -E 'StartupState|[Ll]astmode|LastMode|enqueue start|trying AGAIN|not calling unlock|DisplayManager|switchContext|AudioManager|AudioFocusClient|StateHandlerImpl|CarPlayDSI|DSICarPlay' |
            grep -v -E '[Vv][Ii][Nn][=:]|VIN|[Ii][Mm][Ss][Ii]|[Nn]ame[=:]|[Rr]oute|[Dd]estination' | tail -n 80 | awk '
                BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex; d = "[0-9]"; d5 = d d d d d }
                { gsub(mac, "<redacted>"); gsub(d5 d5 d5 d "*", "<num>"); print substr($0, 1, 240) }'
    fi
    sleep 10
    echo '== second read, 10 s later'
    hmi_copy pcm4-hmi-health.txt 40
} > "$out/hmi-display.txt" 2>&1 || :
# 0.6.5: what the boot-time SD card check (pcm4-bootcard.sh) did this boot.
{
    if [ -f "$run/pcm4-bootcard/result.txt" ] && [ ! -L "$run/pcm4-bootcard/result.txt" ]; then
        grep -E '^[A-Za-z0-9 ._=:,()/<>#+*;!-]*$' "$run/pcm4-bootcard/result.txt" | tail -n 40 | cut -c 1-200
    else
        echo 'pcm4-bootcard: no result this boot (not installed, or not started yet).'
    fi
    bootcard_pid=
    [ ! -r "$run/pcm4-bootcard/pid" ] || IFS= read -r bootcard_pid < "$run/pcm4-bootcard/pid" || :
    case $bootcard_pid in
        ''|*[!0-9]*) echo 'pcm4-bootcard: not running.' ;;
        *) if kill -0 "$bootcard_pid" 2>/dev/null; then echo "pcm4-bootcard: running (PID $bootcard_pid)."; else echo 'pcm4-bootcard: not running.'; fi ;;
    esac
} > "$out/bootcard.txt" 2>&1 || :
if [ -r "$card/pcm4ac-crash-evidence.sh" ]; then
    sh "$card/pcm4ac-crash-evidence.sh" "$out" ||
        echo 'Could not complete native crash evidence collection.'
fi
if [ -f "$root/pcm4ac-pairing-retry" ] && command -v sloginfo >/dev/null 2>&1; then
    sloginfo -t 2>/dev/null | awk '
        /\[cp-graft\]/ {
            gsub(/peer=[0-9A-Fa-f:]+/, "peer=<redacted>")
            print
        }
    ' | tail -n 120 > "$out/bluetooth-graft.txt"
fi
if [ -f "$(installed_file hmi-callback)" ]; then
    if [ -f "$prefix/tmp/pcm4-bt-callback.log" ] && [ ! -L "$prefix/tmp/pcm4-bt-callback.log" ]; then
        tail -n 500 "$prefix/tmp/pcm4-bt-callback.log" > "$out/bluetooth-callback.txt"
    fi
    # HMI side of wireless admission: DSI discovery/connection input,
    # TMDeviceControl states and CarPlayDSIManager.activate (no addresses).
    if [ -f "$prefix/tmp/pcm4-smi-callback.log" ] && [ ! -L "$prefix/tmp/pcm4-smi-callback.log" ]; then
        tail -n 800 "$prefix/tmp/pcm4-smi-callback.log" > "$out/hmi-smi.txt"
    fi
    if command -v sloginfo >/dev/null 2>&1; then
        sloginfo -t 2>/dev/null | awk '
            BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex }
            /TIMEOUT_STARTUP|CDIOManager|CControllerInternalEvent_WatchdogState/ ||
            /dio_manager/ && /exit|terminated|signal|fault|watchdog/ {
                gsub(mac, "<redacted>")
                print
            }
        ' | tail -n 120 > "$out/receiver-slog.txt"
    fi
fi
# Wi-Fi driver log (read-only, no radio command): hotspot join/leave events
# with the driver's reason code, and the module's reported bands (fw_bands:
# whether the module offers 5 GHz at all). Every MAC is replaced by an
# anonymous label (sta1, sta2, ... in order of first appearance).
if command -v sloginfo >/dev/null 2>&1; then
    {
        echo '== Wi-Fi driver events (MACs anonymised) =='
        sloginfo -t 2>/dev/null | awk '
            BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex; n = 0 }
            /MICRO_AP_EV|MICRO_AP_(STA|BSS)|fw_bands|Scan in A band|EVENT: (Deauthenticated|Disassociated|Channel Switch|BW Change)|Region Code|uap_band_cfg|Firmware Init Failed/ {
                line = $0
                while (match(line, mac)) {
                    m = tolower(substr(line, RSTART, RLENGTH))
                    if (!(m in label)) { n++; label[m] = "sta" n }
                    line = substr(line, 1, RSTART - 1) label[m] substr(line, RSTART + RLENGTH)
                }
                print line
                hits++
            }
            END {
                if (!hits) print "no driver Wi-Fi events in the system log (driver may not log them at this level, or the log has wrapped)"
                print "distinct stations: " n
            }
        ' | tail -n 200
    } > "$out/wifi-driver.txt" 2>&1 || :
fi
# 0.7.3 hotspot log (pcm4ac-wifi-ap.sh: start-ap.sh overlay, read-only TX
# power / country / aggregation / Block Ack snapshots, phone count and signal)
# plus one snapshot now. Addresses are never logged; MAC-shaped text replaced.
if [ -f "$ram/wifi-ap.log" ] && [ ! -L "$ram/wifi-ap.log" ]; then
    tail -n 400 "$ram/wifi-ap.log" | awk '
        BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex }
        { gsub(mac, "<redacted>"); print }' > "$out/wifi-ap.txt" 2>/dev/null || :
fi
if [ -f "$root/pcm4ac-wifi-ap.sh" ]; then
    sh "$root/pcm4ac-wifi-ap.sh" snapshot "evidence collection" >> "$out/wifi-ap.txt" 2>&1 || :
fi
# 0.8.0: the hotspot marker the patched uaputl writes (started/stopped).
if [ -f "$ram/hotspot" ] && [ ! -L "$ram/hotspot" ]; then
    echo "hotspot marker: $(sed -n 1p "$ram/hotspot")" >> "$out/wifi-ap.txt" 2>/dev/null || :
fi
# Read-only mDNS / CarPlay network state (no secrets; MACs and device names redacted).
{
    echo '== carplay_cleanup.sh overlay =='
    if grep -qE '^# (pcm4ac-carplay-cleanup|0\.8\.3: SI'\''s CarPlay cleanup script)' "$prefix/etc/scripts/carplay_cleanup.sh" 2>/dev/null; then
        echo 'carplay_cleanup.sh: RAM overlay active'
    elif [ -f "$prefix/etc/scripts/carplay_cleanup.sh" ]; then
        echo 'carplay_cleanup.sh: stock'
    else
        echo 'carplay_cleanup.sh: absent'
    fi
    echo '== mDNS markers =='
    for mf in "$prefix/tmp/carplay_mdns_managed" "$prefix/var/run/mdnsd/mdnsd.pid"; do
        if [ -r "$mf" ] && [ ! -L "$mf" ]; then
            mpid=
            IFS= read -r mpid < "$mf" || :
            case $mpid in
                ''|0|1|*[!0-9]*) echo "$mf: invalid ($mpid)" ;;
                *) if kill -0 "$mpid" 2>/dev/null; then
                       echo "$mf: pid=$mpid (alive)"
                   else
                       echo "$mf: pid=$mpid (dead)"
                   fi ;;
            esac
        else
            echo "$mf: absent"
        fi
    done
    echo '== mdnsd processes =='
    if command -v pidin >/dev/null 2>&1; then
        pidin -p mdnsd -f aen 2>/dev/null | head -n 10
    fi
    echo '== interfaces (MACs redacted) =='
    if command -v ifconfig >/dev/null 2>&1; then
        ifconfig -a 2>/dev/null | awk '
            BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex }
            /^[A-Za-z0-9_.-]+:/ || /[ \t]+inet[6]?[ \t]/ || /[ \t]+status:/ {
                gsub(mac, "<redacted>")
                print substr($0, 1, 200)
            }
        ' | head -n 80
    fi
    echo '== AirPlay/mDNS sockets =='
    if command -v netstat >/dev/null 2>&1; then
        netstat -an 2>/dev/null | grep -E '[.:](5000|5353|7000|7100)([[:space:]]|$)' | head -n 40
    fi
    echo '== system log: mdnsd / dnsmasq / carplay0 =='
    if command -v sloginfo >/dev/null 2>&1; then
        sloginfo -t 2>/dev/null | awk '
            BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex }
            /mDNSResponder|mdnsd|dnsmasq|stopncm|carplay_cleanup|Interface carplay0/ {
                gsub(mac, "<redacted>")
                gsub(/From=[^ ]+/, "From=<redacted>")
                gsub(/D=0x[0-9A-Fa-f]+/, "D=<redacted>")
                print substr($0, 1, 240)
            }
        ' | tail -n 80
    fi
} > "$out/mdns-net.txt" 2>&1 || :
for snapshot in "$ram"/filter.boot.*; do
    if [ -f "$snapshot" ] && [ ! -L "$snapshot" ]; then
        cp "$snapshot" "$out/${snapshot##*/}" || echo "Could not copy PF boot snapshot $snapshot."
    fi
done
if [ -f "$(installed_file firewall.sh)" ] && ! saved_firewall_active; then
    for snapshot in filter.before filter.open filter.wired filter.readback filter.applied; do
        if [ -f "$ram/$snapshot" ] && [ ! -L "$ram/$snapshot" ]; then
            cp "$ram/$snapshot" "$out/$snapshot" || echo "Could not copy PF snapshot $snapshot."
        fi
    done
fi

presence() {
    directory=$1
    shift
    for name in "$@"; do
        if [ -e "$directory/$name" ]; then
            echo "$name present"
        else
            echo "$name absent"
        fi
    done
}

{
    uname -s
    if saved_firewall_active; then
        echo 'Firewall mode for this boot is saved profiles.'
    elif [ -f "$(installed_file firewall.sh)" ]; then
        echo 'Staged firewall mode is temporary anchor.'
    else
        echo 'Wireless overlay absent.'
    fi
    presence "$state" trial.pending trial.consumed enabled resetting
    presence "$ram" decided active runtime-started firewall.saved filter.wired filter.applied
    if [ -f "$root/pcm4ac-native-pf-order" ]; then
        presence "$prefix/tmp" dhcp.opts
    fi
    if [ -f "$root/pcm4ac-pairing-retry" ]; then
        presence "$root" pcm4ac-pairing-retry
        presence "$prefix/tmp" carplay_bt_probe carplay_bt_wake carplay_bt_forget carplay_pair_window
    fi
    if [ -f "$(installed_file hmi-callback)" ]; then
        presence "$root" pcm4ac-hmi-callback
        presence "$prefix/tmp" pcm4-bt-callback.log pcm4-smi-callback.log
        installed=$prefix/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar
        if files_match "$installed" "$card/../pcm4ac-kit/wired/full/pcm4-cluster-addon.jar"; then
            echo 'CN Bluetooth callback add-on installed (with the CarPlay settings page).'
        else
            echo 'CN Bluetooth callback add-on differs from this SD card.'
        fi
        # Can the HMI JVM see the trial flag, and does add-on code run at all?
        ls -ld "$root" "$root/pcm4ac-hmi-callback" 2>&1 | awk '{ print "mode", $1, $3, $NF }'
        presence "$prefix/tmp" pcm4-hmi.log pcm4-hmi-health.txt pcm4-db-health
        if command -v pidin >/dev/null 2>&1; then
            pidin user 2>/dev/null | awk 'NR == 1 || /j9|lsd/' | head -n 4
        fi
    fi
    if [ -S "$prefix/tmp/carplay_si_control.sock" ]; then
        echo 'Integrator control socket present.'
    else
        echo 'Integrator control socket absent.'
    fi
    if [ -r "$ram/runtime.pid" ]; then
        pid=
        IFS= read -r pid < "$ram/runtime.pid" || :
        case $pid in
            ''|0|1|*[!0-9]*) echo 'Runtime PID invalid.' ;;
            *) if kill -0 "$pid" 2>/dev/null; then
                   echo "Runtime PID $pid responds."
               else
                   echo "Runtime PID $pid is absent."
               fi ;;
        esac
    fi
    if [ -f "$card/pcm4ac-media-receipt" ]; then
        if [ -r "$ram/session.media" ]; then
            echo 'Current wireless media receipt (runtime daemon epoch generation session receiver PID):'
            cat "$ram/session.media" || :
        else
            echo 'Current wireless media receipt absent.'
        fi
    elif [ -r "$ram/session.verified" ]; then
        session=
        IFS= read -r session < "$ram/session.verified" || :
        [ "$session" != 1 ] || echo 'Accepted CarPlay session receipt present.'
    fi
    # Which phones the car may dial on its own: flags and counts only.
    for policy in "$state/wireless_policy.conf" "$prefix/mnt/persist/carplay/wireless_policy.conf"; do
        if [ -f "$policy" ] && [ ! -L "$policy" ]; then
            awk -v name="${policy#"$prefix"}" -F= '
                $1 == "wireless" || $1 == "auto" { flag[$1] = $2 }
                $1 == "last_used" && $2 != "" { last = "yes" }
                $1 == "known" { known++ }
                $1 == "denied" { denied++ }
                END {
                    print "Policy " name ": wireless=" (("wireless" in flag) ? flag["wireless"] : "default") \
                        " auto=" (("auto" in flag) ? flag["auto"] : "default") \
                        " last_used=" (last == "" ? "no" : last) " known=" (known + 0) " denied=" (denied + 0)
                }
            ' "$policy" || :
        else
            echo "Policy ${policy#"$prefix"} absent."
        fi
    done
    presence "$root" libpcm4-carplay.so
    presence "$prefix/mnt/app/root/pcm4-projection" enabled
    # Touch setup is logged once, early: search the whole hook log, not a tail.
    # "keeping stock descriptor" means single-touch fallback (no pinch).
    hook_log=$prefix/tmp/carplay_hook.log
    if [ -f "$hook_log" ] && [ ! -L "$hook_log" ]; then
        touch_lines=$(grep -E "Eso_TouchScreen (stock ranges|ranges unreadable)|failed to upgrade Eso_TouchScreen|MU1316 multitouch HID API unavailable|two-finger touch: dio_manager" "$hook_log" | tail -n 4)
        if [ -z "$touch_lines" ]; then
            echo "Touch: no touch setup line in carplay_hook.log."
        else
            case "$touch_lines" in
                *"ranges unreadable"*|*"failed to upgrade"*|*"API unavailable"*)
                    echo "Touch WARNING: single-touch fallback (pinch disabled)." ;;
                *) echo "Touch: multitouch with stock ranges." ;;
            esac
            echo "$touch_lines"
        fi
        # A20: second finger from dio_manager's touch reports.
        two=$(grep -c "two-finger touch started" "$hook_log" || :)
        echo "Two-finger touches forwarded: ${two:-0}."
    else
        echo "Touch: carplay_hook.log absent."
    fi
    # A17: SI state-18 releases and new-device popup refusals (whole log).
    si_log=$prefix/ramdisk/var/run/pcm4-wireless/si.log
    if [ -f "$si_log" ] && [ ! -L "$si_log" ]; then
        released=$(grep -c "state 18 released" "$si_log" || :)
        refusals=$(grep -c "HMI refusal" "$si_log" || :)
        early=$(grep -c "receiver exited before SI cleanup began" "$si_log" || :)
        echo "SI state-18 releases: ${released:-0} (at once, receiver gone first: ${early:-0}); HMI popup refusals: ${refusals:-0}."
        grep -E "state 18 released|receiver exited before SI cleanup|HMI refusal" "$si_log" | tail -n 4 || :
    fi
    # A17: new-phone CarPlay probe after Bluetooth pairing. The callback log
    # carries no addresses; daemon lines do, so only their count is shown.
    bt_log=$prefix/tmp/pcm4-bt-callback.log
    if [ -f "$bt_log" ] && [ ! -L "$bt_log" ]; then
        if grep -q "trusted-device notification requested" "$bt_log"; then
            echo "Bluetooth probe: subscribed to trusted devices."
        else
            echo "Bluetooth probe WARNING: no trusted-device subscription logged."
        fi
        queued=$(grep -c "queued .* probe" "$bt_log" || :)
        echo "Bluetooth probes queued by HMI: ${queued:-0}."
        grep -E "notification|first trusted-device|observed|queued|no probe|could not" "$bt_log" | tail -n 4 || :
        # r6: stock Bluetooth profiles and reconnect attempts around wireless sessions.
        echo "Bluetooth profile changes: $(grep -c ' profiles 0x' "$bt_log" 2>/dev/null), during a wireless session: $(grep -c 'profiles 0x.*wireless session live' "$bt_log" 2>/dev/null)"
        echo "Bluetooth reconnect indicators: $(grep -c 'reconnect indicator=' "$bt_log" 2>/dev/null), during a wireless session: $(grep -c 'reconnect indicator=.*wireless session live' "$bt_log" 2>/dev/null)"
        grep -E "phone deleted from the PCM list|forget request" "$bt_log" | tail -n 2 || :
    else
        echo "Bluetooth probe WARNING: pcm4-bt-callback.log absent (callback never loaded)."
    fi
    if [ -f "$ram/runtime.log" ] && [ ! -L "$ram/runtime.log" ]; then
        received=$(grep -c "new-peer BT probe" "$ram/runtime.log" || :)
        echo "Daemon new-peer Bluetooth probes: ${received:-0}."
        # r6: Wi-Fi station count/signal (no addresses) and PCM-side forgets.
        grep -F "[wifi-sta]" "$ram/runtime.log" | tail -n 6 || :
        echo "Phones forgotten from the PCM device list: $(grep -c 'phone deleted in the PCM device list' "$ram/runtime.log" 2>/dev/null)"
    fi
    if [ -f "$prefix/tmp/pcm4-smi-callback.log" ] && [ ! -L "$prefix/tmp/pcm4-smi-callback.log" ]; then
        echo "Stale device-gone messages dropped by the HMI fix: $(grep -c 'stale device-gone dropped' "$prefix/tmp/pcm4-smi-callback.log" 2>/dev/null)"
    fi
    # A18: wired iAP2 alignment and the vehicle-data path.
    for flag in iap2-align.disabled iap2-align.rejected iap2-wireless-offer.disabled \
        iap2-vehicle.disabled iap2-identity.legacy car-name.disabled car-name-bt; do
        if [ -f "$state/$flag" ]; then
            echo "iAP2 switch present: $flag $(sed -n 1p "$state/$flag" 2>/dev/null | cut -c1-80)"
        fi
    done
    iap2_overlay=$prefix/ramdisk/var/run/pcm4-iap2/iap2.cfg
    # The unit's shell lacks several POSIX tools; A18's align script stopped on one.
    if [ -s "$iap2_overlay" ] && files_match "$prefix/etc/mm/iap2.cfg" "$iap2_overlay"; then
        if grep -q '^carplay=yes' "$iap2_overlay"; then
            echo "Wired iAP2 overlay: active with vehicle, PASCD and wireless offer."
        else
            echo "Wired iAP2 overlay: active with vehicle and PASCD (no wireless offer)."
        fi
    else
        echo "Wired iAP2 overlay: not active (stock /etc/mm/iap2.cfg)."
    fi
    if [ -f "$ram/iap2-align.log" ] && [ ! -L "$ram/iap2-align.log" ]; then
        tail -n 6 "$ram/iap2-align.log"
    fi
    # Car name (A21 r2): the PCM Bluetooth name; the factory name gets
    # " - <family>". The Bluetooth name may carry the owner's name: report
    # only the source (factory+family, factory, custom, fallback+family,
    # fallback, off) and the length, never the name.
    if [ -f "$state/car-name.disabled" ]; then
        echo "Car name: disabled (stock accessory name)."
    elif [ -f "$root/pcm4ac-iap2-align.sh" ]; then
        name_src=$(sh "$root/pcm4ac-iap2-align.sh" name-source 2>/dev/null | sed -n '1s/^\([a-z+]*\) \([0-9]*\)$/source \1, \2 bytes/p')
        echo "Car name: ${name_src:-source unknown}."
        [ -s "$prefix/tmp/pcm4-bt-name" ] || echo "Car name: no Bluetooth name from the HMI this boot (kept name or fallback)."
        [ -s "$state/car-family" ] && echo "Car name: family kept: $(sed -n '1s/[^A-Za-z0-9]//gp' "$state/car-family")." || echo "Car name: no family kept."
    fi
    grep -h "car model" "$prefix/tmp/pcm4-vehicle-hmi.log" 2>/dev/null | tail -n 1 || :
    if [ -f "$ram/runtime.log" ] && [ ! -L "$ram/runtime.log" ]; then
        grep -E "identity aligned|identity unusable" "$ram/runtime.log" | tail -n 1 || :
    fi
    if [ -f "$prefix/tmp/pcm4-vehicle.bin" ] && [ ! -L "$prefix/tmp/pcm4-vehicle.bin" ]; then
        # The CN unit has no od/xxd/hexdump: report size and magic only.
        vsize=$(wc -c < "$prefix/tmp/pcm4-vehicle.bin" | awk '{ print $1 + 0 }')
        if grep -q PVD1 "$prefix/tmp/pcm4-vehicle.bin" 2>/dev/null; then vmagic=PVD1; else vmagic=missing; fi
        echo "HMI vehicle snapshot: size $vsize (expected 18), magic $vmagic."
    else
        echo "HMI vehicle snapshot WARNING: /tmp/pcm4-vehicle.bin absent (Pcm4acVehicleData not running)."
    fi
    # A18 left no snapshot or name file although the HMI logged values: check for
    # temporary files left by a failed rename (A20 writes in place instead).
    for leftover in pcm4-vehicle.bin.new pcm4-bt-name.new pcm4-car-model.new pcm4-vdata.bin.new; do
        [ ! -e "$prefix/tmp/$leftover" ] || echo "HMI file WARNING: /tmp/$leftover left behind (rename failed)."
    done
    if [ -f "$prefix/tmp/pcm4-vehicle-hmi.log" ] && [ ! -L "$prefix/tmp/pcm4-vehicle-hmi.log" ]; then
        grep -E "rename unavailable|Bluetooth name (received|not written)" "$prefix/tmp/pcm4-vehicle-hmi.log" | tail -n 2 || :
    fi
    if [ -f "$prefix/tmp/pcm4-bt-callback.log" ] && [ ! -L "$prefix/tmp/pcm4-bt-callback.log" ]; then
        grep "Bluetooth name notification" "$prefix/tmp/pcm4-bt-callback.log" | tail -n 1 || :
    fi
    if [ -f "$prefix/tmp/pcm4-smi-callback.log" ] && [ ! -L "$prefix/tmp/pcm4-smi-callback.log" ]; then
        skipped=$(grep -c "new-device popup skipped" "$prefix/tmp/pcm4-smi-callback.log" || :)
        echo "CarPlay popup skipped for a known phone: ${skipped:-0}."
        grep "new-device popup" "$prefix/tmp/pcm4-smi-callback.log" | tail -n 2 || :
    fi
    if [ -f "$prefix/tmp/carplay_hook.log" ] && [ ! -L "$prefix/tmp/carplay_hook.log" ]; then
        grep -E "vehicle snapshot file|vehicle data:" "$prefix/tmp/carplay_hook.log" | tail -n 3 || :
    fi
} > "$out/state.txt"

# A18: wired iAP2 detail. The overlay carries the hotspot credentials and the
# unit Bluetooth address, and the driver log can carry device names: copy only
# matching lines, drop credential and name lines, redact addresses.
{
    iap2_overlay=$prefix/ramdisk/var/run/pcm4-iap2/iap2.cfg
    redact='
        BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex }
        /[Ss][Ss][Ii][Dd]|[Pp]assphrase|[Pp]assword|[Nn]ame|[Ss]erial/ { next }
        { gsub(mac, "<redacted>"); print }
    '
    if [ -f "$iap2_overlay" ] && [ ! -L "$iap2_overlay" ]; then
        echo "== overlay iap2.cfg (credentials, names and serials removed) =="
        awk "$redact" "$iap2_overlay"
    fi
    for log in "$ram/iap2-align.log" "$prefix/ramdisk/var/run/pcm4-iap2/vehicle.log" \
        "$prefix/tmp/pcm4-vehicle-hmi.log"; do
        if [ -f "$log" ] && [ ! -L "$log" ]; then
            echo "== ${log#"$prefix"} =="
            tail -n 80 "$log" | awk "$redact"
        fi
    done
    driver_log=$prefix/dev/shmem/iap2.log
    if [ -f "$driver_log" ] && [ ! -L "$driver_log" ]; then
        echo "== /dev/shmem/iap2.log (identification, vehicle, location, Wi-Fi lines) =="
        grep -E "Identif|Vehicle|vehicle|PASCD|Location|location|WiFi|Wifi|wifi|Transport|feature|Exhausted|Bluetooth" "$driver_log" |
            tail -n 160 | awk "$redact"
    fi
} > "$out/iap2-wired.txt" 2>&1 || :

# A19: vehicle data services (docs/VEHICLE_DATA_PROTOCOL.md). Switch files,
# overlay additions, the data server and EXLAP probe logs, motion state and
# the HMI's probe lines. The pairing key (vdata.key) is never read; MAC and
# VIN-like tokens are redacted again here.
{
    redact19='
        BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex }
        /[Ss][Ss][Ii][Dd]|[Pp]assphrase|[Pp]assword|[Ss]erial|[Vv][Ii][Nn]=/ { next }
        { gsub(mac, "<redacted>"); gsub(/[A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9][A-HJ-NPR-Z0-9]/, "<vin?>"); print }
    '
    echo "== switches =="
    for flag in iap2-eap.disabled vdata.disabled vdata.paired iap2-motion.enabled iap2-motion.rejected \
        iap2-a19.rejected exlap-probe.disabled vehicle-wireless.disabled iap2-motion.disabled \
        iap2-eap-wireless.enabled iap2-eap-wireless.rejected keeper.disabled cluster-zoom.disabled \
        cluster-tbt.disabled; do
        if [ -f "$state/$flag" ]; then
            echo "present: $flag $(grep -E '^(signs|yaw|acc)=|rejected' "$state/$flag" 2>/dev/null | awk '{ s = s $0 " " } END { print substr(s, 1, 80) }')"
        fi
    done
    [ ! -f "$state/vdata.key" ] || echo "pairing key present (not copied)"
    [ ! -f "$ram/motion-offered" ] || echo "wireless identification offered motion this boot"
    [ ! -f "$ram/eap-offered" ] || echo "wireless identification offered the car data app channel this boot"
    # A21: CarPlay settings page switches, motion calibration, car name length.
    # Only lines of the expected shape are printed; the name itself never.
    echo "== A21 settings (/tmp/pcm4-flags-state) =="
    if [ -f "$prefix/tmp/pcm4-flags-state" ] && [ ! -L "$prefix/tmp/pcm4-flags-state" ]; then
        grep -E '^(vehicle|eap|motion|zoom|tbt)=[01]$' "$prefix/tmp/pcm4-flags-state" | head -n 5
    else
        echo "absent (keeper not running)"
    fi
    [ ! -e "$prefix/tmp/pcm4-flags-request" ] || echo "a settings request is pending"
    if [ -f "$ram/car-name" ] && [ ! -L "$ram/car-name" ]; then
        echo "daemon car name file: $(sed -n 1p "$ram/car-name" | awk '{ print length($0) }') chars"
    else
        echo "daemon car name file: absent (stock or start-up name)"
    fi
    echo "== motion calibration =="
    for cal in "$state/motion-calibration" "$prefix/tmp/pcm4-motion-calibration" "$prefix/tmp/pcm4-motion-state"; do
        if [ -f "$cal" ] && [ ! -L "$cal" ]; then
            echo "-- ${cal#"$prefix"}"
            grep -E '^[A-Za-z0-9 ._=:/()+-]*$' "$cal" | head -n 16 | cut -c 1-160
        else
            echo "-- ${cal#"$prefix"}: absent"
        fi
    done
    if [ -f "$prefix/tmp/pcm4-motion.bin" ] && [ ! -L "$prefix/tmp/pcm4-motion.bin" ]; then
        size=$(wc -c < "$prefix/tmp/pcm4-motion.bin" | awk '{ print $1 + 0 }')
        if grep -q PVM1 "$prefix/tmp/pcm4-motion.bin" 2>/dev/null; then magic=PVM1; else magic=missing; fi
        echo "/tmp/pcm4-motion.bin: size $size magic $magic samples $(( (size - 12) / 16 ))"
    else
        echo "/tmp/pcm4-motion.bin: absent (no HMI motion writer)"
    fi
    if [ -f "$ram/iap2-align.log" ] && [ ! -L "$ram/iap2-align.log" ]; then
        echo "== keeper lines =="
        grep -E 'keeper|setting |motion calibration|car name for the daemon' "$ram/iap2-align.log" | tail -n 30 | awk "$redact19"
    fi
    iap2_overlay=$prefix/ramdisk/var/run/pcm4-iap2/iap2.cfg
    if [ -f "$iap2_overlay" ] && [ ! -L "$iap2_overlay" ]; then
        grep -E '^protocol=local\.pcm4\.vdata|^types=|^; pcm4:' "$iap2_overlay" | sed 's/^/overlay: /'
    fi
    echo "== /tmp/pcm4-vdata.bin header =="
    if [ -f "$prefix/tmp/pcm4-vdata.bin" ] && [ ! -L "$prefix/tmp/pcm4-vdata.bin" ]; then
        echo "size $(wc -c < "$prefix/tmp/pcm4-vdata.bin" | awk '{ print $1 + 0 }')"
        if grep -q PVD2 "$prefix/tmp/pcm4-vdata.bin" 2>/dev/null; then echo "magic PVD2"; else echo "magic missing"; fi
    else
        echo "absent (Pcm4acVehicleData PVD2 not running)"
    fi
    for log in "$prefix/ramdisk/var/run/pcm4-iap2/vdata.log" "$ram/exlap-probe.log"; do
        if [ -f "$log" ] && [ ! -L "$log" ]; then
            echo "== ${log#"$prefix"} =="
            tail -n 400 "$log" | awk "$redact19"
        fi
    done
    if [ -f "$prefix/tmp/pcm4-vehicle-hmi.log" ] && [ ! -L "$prefix/tmp/pcm4-vehicle-hmi.log" ]; then
        echo "== HMI probe lines =="
        grep -E 'probe |motion check|motion calibration|motion file' "$prefix/tmp/pcm4-vehicle-hmi.log" | tail -n 60 | awk "$redact19"
    fi
    if [ -f "$prefix/tmp/carplay_hook.log" ] && [ ! -L "$prefix/tmp/carplay_hook.log" ]; then
        echo "== hook vehicle lines =="
        grep -E 'vehicle data:|motion map|motion requested|Identify|StartLocationInformation|PAGCD|PAACD|PASCD|VehicleStatus' \
            "$prefix/tmp/carplay_hook.log" | tail -n 40 | awk "$redact19"
    fi
    if [ -f "$ram/runtime.log" ] && [ ! -L "$ram/runtime.log" ]; then
        echo "== runtime motion / identification lines =="
        grep -E 'motion|identification rejected|identification location|car name|EA session|ignoring EA|app channel' \
            "$ram/runtime.log" | tail -n 30 | awk "$redact19"
    fi
    echo "== /dev sensor-like nodes (names only) =="
    ls "$prefix/dev" 2>/dev/null | grep -i -E 'gyro|imu|sensor|accel|inertial|dr|gps|gnss|i2c|spi|ipod' | head -n 60
    echo "== process names (names only) =="
    if command -v pidin >/dev/null 2>&1; then
        pidin -F '%N' 2>/dev/null | sed 's|.*/||' | sort -u |
            grep -i -E 'gyro|imu|sensor|gps|gnss|nav|dr|exlap|rdi|iap|ipod|vdata|vehicle' | head -n 60
    fi
} > "$out/vehicle-data.txt" 2>&1 || :

# A20: when wireless CarPlay waits for ignition. The access point comes from
# the stock Wi-Fi stack; /tmp/uaputl.cfg holds the hotspot name and passphrase,
# so only its presence and age order are recorded, never its content.
{
    echo "== uptime =="
    if command -v uptime >/dev/null 2>&1; then uptime 2>/dev/null || :; fi
    echo "== access point =="
    if [ -f "$prefix/tmp/uaputl.cfg" ]; then echo "uaputl.cfg present (not copied)"; else echo "uaputl.cfg absent"; fi
    if ! command -v ifconfig >/dev/null 2>&1; then
        echo "ifconfig unavailable"
    elif ifconfig uap0 >/dev/null 2>&1; then
        ifconfig uap0 2>/dev/null | awk '
            BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex }
            /flags=|inet |status/ { gsub(mac, "<redacted>"); print }
        '
    else
        echo "uap0 not present"
    fi
    # 0.6.17: stock AirPlay takes its device ID from the primary interface MAC
    # (libairplay GetPrimaryMACAddress); the daemon sends CP_DEVICE_ID (unit.env)
    # over Bluetooth and CarPlay Control. Interfaces in ifconfig order, each
    # compared with CP_DEVICE_ID. No address is recorded.
    echo "== interface MACs vs CP_DEVICE_ID (addresses not recorded) =="
    device_id=
    if [ -f "$state/unit.env" ] && [ ! -L "$state/unit.env" ]; then
        device_id=$(sed -n "s/^export CP_DEVICE_ID='\([0-9A-Fa-f:]*\)'\$/\1/p" "$state/unit.env" 2>/dev/null | sed -n 1p) ||
            device_id=
    fi
    if [ -z "$device_id" ]; then
        echo "CP_DEVICE_ID unreadable"
    elif ! command -v ifconfig >/dev/null 2>&1; then
        echo "ifconfig unavailable"
    else
        ifconfig -a 2>/dev/null | awk -v want="$device_id" '
            BEGIN { want = tolower(want) }
            /^[A-Za-z][A-Za-z0-9_]*:/ { name = $1; sub(/:$/, "", name); n++; order[n] = name; next }
            {
                for (i = 1; i <= NF; i++)
                    if (name != "" && !(name in mac) &&
                        $i ~ /^[[:xdigit:]][[:xdigit:]](:[[:xdigit:]][[:xdigit:]])(:[[:xdigit:]][[:xdigit:]])(:[[:xdigit:]][[:xdigit:]])(:[[:xdigit:]][[:xdigit:]])(:[[:xdigit:]][[:xdigit:]])$/)
                        mac[name] = tolower($i)
            }
            END {
                for (i = 1; i <= n; i++) {
                    nm = order[i]
                    if (!(nm in mac)) print i " " nm " no MAC"
                    else print i " " nm " " (mac[nm] == want ? "same as CP_DEVICE_ID" : "different")
                }
            }
        '
    fi
    for marker in "$prefix/tmp/dhcp.opts" "$prefix/tmp/uselocalnet"; do
        [ ! -e "$marker" ] || echo "${marker##*/} present"
    done
    echo "== runtime milestones (first and last of each) =="
    if [ -f "$ram/runtime.log" ] && [ ! -L "$ram/runtime.log" ]; then
        for pattern in "startupFinishedFlag" "HMI wait fallback" "deferring cold-boot" "car uplink" \
            "uaputl" "BSS" "entering passive uap0 watch" "cold-boot connect" "dial" "connected"; do
            awk -v p="$pattern" '
                BEGIN { hex = "[[:xdigit:]][[:xdigit:]]"; mac = hex ":" hex ":" hex ":" hex ":" hex ":" hex }
                index($0, p) { n++; if (n == 1) first = $0; last = $0 }
                END {
                    if (!n) { print p ": none"; exit }
                    gsub(mac, "<redacted>", first); gsub(mac, "<redacted>", last)
                    print p ": " n " lines"; print "  first: " first
                    if (n > 1) print "  last:  " last
                }
            ' "$ram/runtime.log"
        done
    else
        echo "runtime.log absent"
    fi
    echo "== wireless processes (names only) =="
    if command -v pidin >/dev/null 2>&1; then
        pidin -F '%N' 2>/dev/null | sed 's|.*/||' | sort -u |
            grep -i -E 'wireless|uap|wpa|hostap|dnsmasq|dhcp|mlan|wifi|wlan' | head -n 30
    fi
} > "$out/ap-timeline.txt" 2>&1 || :

# Alt Screen: PCM4 hook traces (stream 111 setup, paired key, decrypt) and
# the cluster video health line. Neither carries addresses.
if [ -f "$prefix/tmp/pcm4-hook.log" ] && [ ! -L "$prefix/tmp/pcm4-hook.log" ]; then
    # r6: 200 lines did not reach back to the end of a 2 min old session.
    tail -n 1500 "$prefix/tmp/pcm4-hook.log" > "$out/pcm4-hook.txt" || :
fi
if [ -f "$prefix/tmp/pcm4-video-health.txt" ] && [ ! -L "$prefix/tmp/pcm4-video-health.txt" ]; then
    cp "$prefix/tmp/pcm4-video-health.txt" "$out/pcm4-video-health.txt" || :
fi
# A21 r3 cluster map zoom: the HMI's MapScale log (numbers and fixed words
# only: steps, auto-zoom, scale, gate, result), the last step record and the
# hook's zoom traces. Lines of any other shape are dropped.
{
    echo "== switch =="
    if [ -f "$prefix/tmp/pcm4-flags-state" ] && [ ! -L "$prefix/tmp/pcm4-flags-state" ]; then
        grep -E '^zoom=[01]$' "$prefix/tmp/pcm4-flags-state" | head -n 1
    else
        echo "flags state absent (default on)"
    fi
    [ ! -f "$state/cluster-zoom.disabled" ] || echo "present: cluster-zoom.disabled"
    [ ! -f "$prefix/mnt/app/root/pcm4-projection/cluster-zoom-invert" ] || echo "present: cluster-zoom-invert"
    echo "== /tmp/pcm4-cluster-zoom.log (HMI, last 200) =="
    if [ -f "$prefix/tmp/pcm4-cluster-zoom.log" ] && [ ! -L "$prefix/tmp/pcm4-cluster-zoom.log" ]; then
        grep -E '^(PCM4ZOOMLOG1 restarted at [0-9]+ bytes|[0-9]+( [a-z_]+=-?[0-9a-z-]+)+)$' \
            "$prefix/tmp/pcm4-cluster-zoom.log" | tail -n 200 | cut -c 1-240
    else
        echo "absent (no MapScale request since boot)"
    fi
    echo "== /tmp/pcm4-cluster-zoom (last step record) =="
    if [ -f "$prefix/tmp/pcm4-cluster-zoom" ] && [ ! -L "$prefix/tmp/pcm4-cluster-zoom" ]; then
        grep -E '^(PCM4ZOOM1|END1|[0-9]+ [0-9]+ -?[0-9]+ -?[0-9]+)$' "$prefix/tmp/pcm4-cluster-zoom" | head -n 3
    else
        echo "absent"
    fi
    echo "== hook zoom traces =="
    if [ -f "$prefix/tmp/pcm4-hook.log" ] && [ ! -L "$prefix/tmp/pcm4-hook.log" ]; then
        grep -E 'zoom' "$prefix/tmp/pcm4-hook.log" | grep -E '^[A-Za-z0-9 ._=:,()/-]*$' | tail -n 200 | cut -c 1-200
    fi
} > "$out/cluster-zoom.txt" 2>&1 || :
# A21 r4 cluster turn-by-turn: the HMI's route guidance log (ClusterTbt:
# decoded numbers and enums only, street names as their length; no position,
# names or identifiers) and the hook's route guidance/bus traces. Lines of any
# other shape are dropped.
{
    echo "== switch =="
    if [ -f "$prefix/tmp/pcm4-flags-state" ] && [ ! -L "$prefix/tmp/pcm4-flags-state" ]; then
        grep -E '^tbt=[01]$' "$prefix/tmp/pcm4-flags-state" | head -n 1
    else
        echo "flags state absent (default on)"
    fi
    [ ! -f "$state/cluster-tbt.disabled" ] || echo "present: cluster-tbt.disabled"
    echo "== /tmp/pcm4-rgd.log (HMI, last 300) =="
    if [ -f "$prefix/tmp/pcm4-rgd.log" ] && [ ! -L "$prefix/tmp/pcm4-rgd.log" ]; then
        grep -E '^(PCM4RGDLOG1 restarted at [0-9]+ bytes|[0-9]+ [a-z][A-Za-z0-9 ._=:,/;-]*)$' \
            "$prefix/tmp/pcm4-rgd.log" | tail -n 300 | cut -c 1-240
    else
        echo "absent (HMI without cluster turn-by-turn, or no navigation service yet)"
    fi
    echo "== hook route guidance and bus traces =="
    # 0.7.21: the hook's numbers-only route lines (state, maneuver count, list,
    # maneuver index and type, zero hold, source rename) are in carplay_hook.log.
    if [ -f "$prefix/tmp/carplay_hook.log" ] && [ ! -L "$prefix/tmp/carplay_hook.log" ]; then
        grep -E '\[RGD\] rgd (upd|man|zero|route end|source)' "$prefix/tmp/carplay_hook.log" |
            grep -E '^[]A-Za-z0-9 ._=:,()/>[-]*$' | tail -n 400 | cut -c 1-200
    fi
    if [ -f "$prefix/tmp/pcm4-hook.log" ] && [ ! -L "$prefix/tmp/pcm4-hook.log" ]; then
        grep -E '[Rr]oute|rgd|RGD|0x52|5200|bus|Java server|HELLO|sync snapshot' "$prefix/tmp/pcm4-hook.log" |
            grep -E '^[A-Za-z0-9 ._=:,()/<>\[\]#+-]*$' | tail -n 200 | cut -c 1-200
    fi
    # r5 wired: mm-ipod launcher and preload (libpcm4-iap2-rgd.so). Its log
    # never holds phone text; lines of another shape are dropped anyway.
    rgd_dir=$prefix/ramdisk/var/run/pcm4-iap2
    echo "== wired add-on (mm-ipod launcher) =="
    for flag in iap2-rgd.disabled iap2-rgd.rejected iap2-usbid.rejected; do
        [ ! -f "$state/$flag" ] || echo "present: $flag"
    done
    for f in mm-ipod.stock rgd.rejected usbid.rejected; do
        [ ! -f "$rgd_dir/$f" ] || echo "present: $f"
    done
    # 0.8.2: the USB phone's address is never copied, only whether it is there.
    [ ! -f "$prefix/ramdisk/var/run/pcm4-wireless/usb-phone" ] || echo "present: usb-phone"
    for f in rgd.state launcher.log rgd.log; do
        echo "-- $f"
        if [ -f "$rgd_dir/$f" ] && [ ! -L "$rgd_dir/$f" ]; then
            grep -E '^[A-Za-z0-9 ._=:,()/<>#+*;!-]*$' "$rgd_dir/$f" | grep -v -E '([0-9A-Fa-f][0-9A-Fa-f]:){5}' |
                tail -n 200 | cut -c 1-200
        else
            echo "absent"
        fi
    done
    echo "== mm-ipod driver log: identification and route guidance =="
    if [ -f "$prefix/dev/shmem/iap2.log" ] && [ ! -L "$prefix/dev/shmem/iap2.log" ]; then
        grep -E 'Identification|Exhausted Identify|custom messages|RouteGuidance|Route Guidance|DeviceTransport|0x4[eE]0[eE]|msgid=0x52|0x52[0-9a-fA-F][0-9a-fA-F]|Invalid packet' \
            "$prefix/dev/shmem/iap2.log" | grep -v -E '[Ss]erial|[Nn]ame|([0-9A-Fa-f][0-9A-Fa-f]:){5}' |
            grep -E '^[A-Za-z0-9 ._=:,()/<>\[\]#+*-]*$' | tail -n 120 | cut -c 1-200
    else
        echo "absent"
    fi
} > "$out/cluster-tbt.txt" 2>&1 || :

if [ -f "$card/pcm4ac-firewall.awk" ]; then
    sh "$card/promotion-check.sh" snapshot "$out/filter.gem" > "$out/firewall-gem.txt" 2>&1 ||
        echo 'GEM-time PF readback failed. See firewall-gem.txt.'
fi

scratch=$run/.pcm4-wireless-probe.$$
if ! mkdir "$scratch"; then
    echo 'FAIL: could not create a scratch directory under /ramdisk/var/run.' > "$out/preflight.txt"
    cat "$out/preflight.txt"
    exit 1
fi
trap 'rm -rf "$scratch"' 0
trap 'exit 1' 1 2 15
if (
    echo 'PCM4 wireless scratch probe' > "$scratch/first" &&
    mv "$scratch/first" "$scratch/second" &&
    echo 'PCM4 wireless scratch probe' > "$scratch/first" &&
    mv -f "$scratch/first" "$scratch/second" &&
    cp "$scratch/second" "$scratch/copy" &&
    files_match "$scratch/second" "$scratch/copy"
); then
    echo 'PASS: SD1 logging, RAM directory and replacement, and file verification.' > "$out/preflight.txt"
else
    echo 'FAIL: RAM file creation, replacement, copy or comparison failed.' > "$out/preflight.txt"
    cat "$out/preflight.txt"
    exit 1
fi
cat "$out/preflight.txt"
