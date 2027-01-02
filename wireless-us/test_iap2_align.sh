#!/bin/sh
# Host test for pcm4ac-iap2-align.sh (A18 overlay + A19 EAP/motion/staged fallback).
# Runs the real script under a fake root; the stock file is a symlink there, and
# "ln -sf" over it stands in for the QNX process-manager link "ln -sP".
set -eu
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'kill $(jobs -p) 2>/dev/null || :; rm -rf "$t"' 0
fail() { echo "FAIL: $*"; [ ! -f "$t/out.log" ] || sed 's/^/  | /' "$t/out.log"; exit 1; }

setup() {
    rm -rf "$t/r"
    mkdir -p "$t/r/etc/mm" "$t/r/mnt/app/root/pcm4-wireless" "$t/r/mnt/persist/pcm4-wireless" \
             "$t/r/ramdisk/var/run/pcm4-wireless" "$t/r/dev/shmem" "$t/r/tmp"
    cat > "$t/r/etc/mm/iap2.cfg.real" <<'EOF'
[accessory]
name=PCM
manufacturer=Porsche
model=PCM4
firmware_version=1.0
hardware_version=1
[transport]
type=usbhost
[location]
enable=yes
types=GPGGA,GPRMC
[eap]
enable=yes
multisessionperprotocol=yes
protocol=com.porsche.pcm.carplay.exlap,match::0
protocol=com.volkswagen.exlap,match::0
maxbufsize=32768
[power]
enable=yes
EOF
    # IAP2_STOCK_FIXTURE: a region's stock iap2.cfg (test_region_iap2_align.sh).
    [ -z "${IAP2_STOCK_FIXTURE:-}" ] || cp "$IAP2_STOCK_FIXTURE" "$t/r/etc/mm/iap2.cfg.real"
    cp "$t/r/etc/mm/iap2.cfg.real" "$t/r/etc/mm/iap2.cfg"
    printf "export CP_BT_MAC='00:11:22:33:44:55'\nexport CP_SSID='testnet'\nexport CP_PASSPHRASE='secretpass'\nexport CP_CHANNEL='36'\n" \
        > "$t/r/mnt/persist/pcm4-wireless/unit.env"
    : > "$t/r/dev/shmem/iap2.log"
}

# Run the script in the background; $1 = seconds before it is stopped.
run() {
    : > "$t/out.log"
    PCM4_WIRELESS_ROOT_PREFIX="$t/r" PCM4_IAP2_LINK="ln -sf" PCM4_IAP2_GUARD_PERIOD=1 PCM4_IAP2_OFFER_WAIT=0 \
        PCM4_KEEPER_ONCE=1 sh "$here/pcm4ac-iap2-align.sh" start >> "$t/out.log" 2>&1 &
    pid=$!
    sleep "$1"
}
stop() { kill "$pid" 2>/dev/null || :; wait "$pid" 2>/dev/null || :; }
state=$t/r/mnt/persist/pcm4-wireless
cfg=$t/r/etc/mm/iap2.cfg
overlay=$t/r/ramdisk/var/run/pcm4-iap2/iap2.cfg

# 1. Default A19: EAP protocol added once, inside [eap]; no motion types.
setup
mv "$cfg" "$cfg.file"; ln -s "$cfg.file" "$cfg"
run 2
[ -L "$cfg" ] && cmp -s "$cfg" "$overlay" || fail "overlay not linked"
[ "$(grep -c '^protocol=local.pcm4.vdata,match::0$' "$overlay")" = 1 ] || fail "EAP line count"
awk '/^\[/{s=$0} /local.pcm4.vdata/{print s}' "$overlay" | grep -qx '\[eap\]' || fail "EAP line outside [eap]"
grep -q '^types=GPGGA,GPRMC,PASCD$' "$overlay" || fail "location types (default)"
grep -q 'cable data channel\|External Accessory protocol local.pcm4.vdata added' "$t/out.log" || fail "EAP log"
grep -q 'secretpass\|testnet\|00:11:22' "$t/out.log" && fail "secret in log"
grep -q 'keeper started: vehicle=1 eap=0 motion=1 zoom=1 tbt=1' "$t/out.log" || fail "start runs the keeper"
[ "$(cat "$t/r/tmp/pcm4-flags-state")" = "vehicle=1
eap=0
motion=1
zoom=1
tbt=1
aggr=0
early=0
wait=1
navwait=20
spatial=0
spatialok=0" ] || fail "default flag state"
stop

# 2. Motion opt-in: PAGCD,PAACD appended.
setup
mv "$cfg" "$cfg.file"; ln -s "$cfg.file" "$cfg"
printf 'signs=+-+\nyaw=rad\n' > "$state/iap2-motion.enabled"
run 2
grep -q '^types=GPGGA,GPRMC,PASCD,PAGCD,PAACD$' "$overlay" || fail "motion types"
grep -q 'PAGCD,PAACD added' "$t/out.log" || fail "motion log"
# 3. Rejection with A19 items -> iap2-a19.rejected, overlay removed.
echo "IdentificationRejected" >> "$t/r/dev/shmem/iap2.log"
sleep 3
[ -f "$state/iap2-a19.rejected" ] || fail "a19 rejection marker"
[ ! -f "$state/iap2-align.rejected" ] || fail "align marker written too early"
[ ! -L "$cfg" ] || ! cmp -s "$cfg" "$overlay" || fail "overlay still active after rejection"
stop

# 4. Next boot after an A19 rejection: A18 overlay (no EAP, no motion); a new rejection -> align marker.
rm -f "$t/r/etc/mm/iap2.cfg"; cp "$t/r/etc/mm/iap2.cfg.real" "$cfg.file"; ln -s "$cfg.file" "$cfg"
: > "$t/r/dev/shmem/iap2.log"
rm -rf "$t/r/ramdisk/var/run/pcm4-iap2"
run 2
! grep -q 'local.pcm4.vdata' "$overlay" || fail "EAP after a19 rejection"
grep -q '^types=GPGGA,GPRMC,PASCD$' "$overlay" || fail "motion after a19 rejection"
echo "Exhausted Identify attempts" >> "$t/r/dev/shmem/iap2.log"
sleep 3
[ -f "$state/iap2-align.rejected" ] || fail "align rejection marker"
stop

# 5. Kill switch: iap2-eap.disabled keeps the A18 [eap].
setup
mv "$cfg" "$cfg.file"; ln -s "$cfg.file" "$cfg"
: > "$state/iap2-eap.disabled"
run 2
! grep -q 'local.pcm4.vdata' "$overlay" || fail "EAP despite kill switch"
stop

# 6. Stock config without [eap]: overlay still valid, a comment says why.
setup
grep -v '^protocol=\|^\[eap\]\|^multisession\|^maxbuf' "$t/r/etc/mm/iap2.cfg.real" > "$cfg.file"; rm "$cfg"; ln -s "$cfg.file" "$cfg"
run 2
cmp -s "$cfg" "$overlay" || fail "overlay without [eap]"
grep -q '^; pcm4: no \[eap\] protocol line' "$overlay" || fail "no-eap comment"
stop

# 7. Car name: the PCM Bluetooth name as set; the factory name ("PORSCHE BT
# XXXX", any case) gets " - <family>"; no valid Bluetooth name:
# "Porsche PCM <MAC id> - <family>"; no family or over 32 bytes: no suffix.
# A18 field failure: the unit has no printf.
setup
nm() { PCM4_WIRELESS_ROOT_PREFIX="$t/r" sh "$here/pcm4ac-iap2-align.sh" name 0 2>/dev/null; }
src() { PCM4_WIRELESS_ROOT_PREFIX="$t/r" sh "$here/pcm4ac-iap2-align.sh" name-source 2>/dev/null; }
model() { echo "$1" > "$t/r/tmp/pcm4-car-model"; }
bt() { echo "$1" > "$t/r/tmp/pcm4-bt-name"; }
[ "$(nm)" = "Porsche PCM 4455" ] || fail "MAC fallback name: '$(nm)'"
[ "$(src)" = "fallback 16" ] || fail "fallback source: '$(src)'"
model "Macan"
[ "$(nm)" = "Porsche PCM 4455 - Macan" ] || fail "fallback + family: '$(nm)'"
[ "$(src)" = "fallback+family 24" ] || fail "fallback+family source: '$(src)'"
[ ! -f "$state/car-name-bt.last" ] || fail "fallback cached"
rm "$state/car-family"
model Taycan
[ "$(nm)" = "Porsche PCM 4455" ] || fail "fallback, no family: '$(nm)'"
# Old caches (A20 car-name, r7 car-name2) are not read.
echo "Old Name" > "$state/car-name"
echo "Cayenne 1A2B" > "$state/car-name2"
bt "PORSCHE BT 1234"
[ "$(nm)" = "PORSCHE BT 1234" ] || fail "factory, no family: '$(nm)'"
[ "$(src)" = "factory 15" ] || fail "factory source: '$(src)'"
# The HMI model table -> family.
for row in "911:911" "911 Cabriolet:911" "911 Targa:911" "911 Turbo:911" "911 Turbo Cabriolet:911" \
    "911 GT3:911" "911 GT2 RS:911" "911 GT3 Touring:911" "911 GT3 RS:911" "911 Speedster:911" \
    "Cayman:Cayman" "Cayman GT4:Cayman" "Cayman GT4 RS:Cayman" "Boxster:Boxster" "Boxster Spyder:Boxster" \
    "Macan:Macan" "Cayenne:Cayenne" "Cayenne Turbo:Cayenne" "Panamera:Panamera" \
    "Panamera Sport Turismo:Panamera"; do
    rm -f "$state/car-family"
    model "${row%:*}"
    [ "$(nm)" = "PORSCHE BT 1234 - ${row#*:}" ] || fail "model '${row%:*}': '$(nm)'"
done
[ "$(src)" = "factory+family 26" ] || fail "factory+family source: '$(src)'"
for odd in Porsche "" Taycan unknown "Turbo 911" 911Turbo macan; do
    rm -f "$state/car-family"
    model "$odd"
    [ "$(nm)" = "PORSCHE BT 1234" ] || fail "model '$odd' gave a suffix: '$(nm)'"
done
model "Macan"
[ "$(nm)" = "PORSCHE BT 1234 - Macan" ] || fail "factory + Macan: '$(nm)'"
[ "$(sed -n 1p "$state/car-name-bt.last")" = "PORSCHE BT 1234" ] || fail "Bluetooth name not kept"
[ "$(sed -n 1p "$state/car-family")" = "Macan" ] || fail "family not kept"
# Before the HMI has written its files: the kept name and family.
rm "$t/r/tmp/pcm4-bt-name" "$t/r/tmp/pcm4-car-model"
[ "$(nm)" = "PORSCHE BT 1234 - Macan" ] || fail "kept name and family before the HMI: '$(nm)'"
model Porsche
[ "$(nm)" = "PORSCHE BT 1234 - Macan" ] || fail "unknown model replaced the kept family: '$(nm)'"
model "Cayenne Coupe"
bt "porsche bt ab1c"
[ "$(nm)" = "porsche bt ab1c - Cayenne" ] || fail "lowercase factory name: '$(nm)'"
bt "My Car"
[ "$(nm)" = "My Car" ] || fail "renamed Bluetooth name got a suffix: '$(nm)'"
[ "$(src)" = "custom 6" ] || fail "custom source: '$(src)'"
bt "PORSCHE BT 12345"
[ "$(nm)" = "PORSCHE BT 12345" ] || fail "five-character id taken as factory: '$(nm)'"
bt "Porsche BT 1234 Anna"
[ "$(nm)" = "Porsche BT 1234 Anna" ] || fail "extended factory name: '$(nm)'"
bt '12345678901234567890123456789012'
[ "$(nm)" = "12345678901234567890123456789012" ] || fail "32-byte Bluetooth name refused"
touch "$state/car-name-bt"
[ "$(nm)" = "12345678901234567890123456789012" ] || fail "car-name-bt (no-op)"
rm "$state/car-name-bt" "$state/car-name-bt.last"
# A factory name with any family fits 32 bytes (the suffix rule never cuts a name).
model "Panamera Sport Turismo"
bt "PORSCHE BT 1234"
[ "$(nm)" = "PORSCHE BT 1234 - Panamera" ] || fail "factory + Panamera"
# Invalid Bluetooth names: fallback with the family.
rm "$state/car-name-bt.last"
printf 'Bad\001Name\n' > "$t/r/tmp/pcm4-bt-name"
[ "$(nm)" = "Porsche PCM 4455 - Panamera" ] || fail "control character accepted: '$(nm)'"
bt "-n"
[ "$(nm)" = "Porsche PCM 4455 - Panamera" ] || fail "option-like name accepted"
bt 'My "Car"'
[ "$(nm)" = "Porsche PCM 4455 - Panamera" ] || fail "quoted name accepted"
bt '123456789012345678901234567890123'
[ "$(nm)" = "Porsche PCM 4455 - Panamera" ] || fail "33-byte name accepted"
rm -f "$state/car-family" "$t/r/tmp/pcm4-car-model"
[ "$(nm)" = "Porsche PCM 4455" ] || fail "fallback, no family kept: '$(nm)'"
touch "$state/car-name.disabled"
[ -z "$(nm)" ] || fail "car-name.disabled"
[ "$(src)" = "off 0" ] || fail "off source: '$(src)'"

# 9. A21 keeper: settings requests, calibration hand-over, car name for the daemon.
setup
keep() {
    rm -rf "$t/r/ramdisk/var/run/pcm4-iap2/keeper.lock"
    PCM4_WIRELESS_ROOT_PREFIX="$t/r" PCM4_KEEPER_ONCE=1 sh "$here/pcm4ac-iap2-align.sh" keep >> "$t/out.log" 2>&1
}
fstate() { awk '{ s = s (NR > 1 ? " " : "") $0 } END { print s }' "$t/r/tmp/pcm4-flags-state"; }
: > "$t/out.log"
keep
[ "$(fstate)" = "vehicle=1 eap=0 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "keeper defaults: $(fstate)"
printf 'vehicle=0\neap=1\nmotion=0\nzoom=0\ntbt=0\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ -f "$state/vehicle-wireless.disabled" ] && [ -f "$state/iap2-eap-wireless.enabled" ] &&
    [ -f "$state/iap2-motion.disabled" ] && [ -f "$state/cluster-zoom.disabled" ] &&
    [ -f "$state/cluster-tbt.disabled" ] || fail "flags not applied"
[ ! -e "$t/r/tmp/pcm4-flags-request" ] || fail "request not consumed"
[ "$(fstate)" = "vehicle=0 eap=1 motion=0 zoom=0 tbt=0 aggr=0 early=0 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "state after request: $(fstate)"
printf 'motion=1\nvehicle=1\nzoom=1\ntbt=1\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ ! -f "$state/vehicle-wireless.disabled" ] && [ ! -f "$state/iap2-motion.disabled" ] &&
    [ ! -f "$state/cluster-zoom.disabled" ] && [ ! -f "$state/cluster-tbt.disabled" ] &&
    [ -f "$state/iap2-eap-wireless.enabled" ] || fail "partial request"
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "state after partial request: $(fstate)"
printf 'eap=0;touch /x\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ -f "$state/iap2-eap-wireless.enabled" ] && [ ! -e "$t/r/tmp/pcm4-flags-request" ] || fail "odd request applied or kept"
printf 'eap=0\n' > "$t/req.real"; ln -s "$t/req.real" "$t/r/tmp/pcm4-flags-request"
keep
[ -f "$state/iap2-eap-wireless.enabled" ] && [ -f "$t/req.real" ] && [ ! -e "$t/r/tmp/pcm4-flags-request" ] ||
    fail "linked request followed"
printf 'eap=2\nvehicle=yes\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "invalid values applied: $(fstate)"
# 0.7.9: Wireless start wait (wait=1|5|10|15 -> wifi-settle.conf seconds=N)
printf 'wait=5\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ "$(cat "$state/wifi-settle.conf")" = "seconds=5" ] || fail "wait=5 not written"
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=5 navwait=20 spatial=0 spatialok=0" ] || fail "state after wait=5: $(fstate)"
grep -q 'setting wait=5: wifi-settle.conf written' "$t/out.log" || fail "wait log"
printf 'tbt=0\nwait=10\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ "$(cat "$state/wifi-settle.conf")" = "seconds=10" ] && [ -f "$state/cluster-tbt.disabled" ] || fail "wait=10 with tbt"
for bad in 'wait=7' 'wait=0' 'wait=5;rm' 'wait=' 'wait=105' 'wait=11' 'wait=01'; do
    printf '%s\n' "$bad" > "$t/r/tmp/pcm4-flags-request"
    keep
    [ "$(cat "$state/wifi-settle.conf")" = "seconds=10" ] || fail "bad wait applied: $bad"
done
printf 'wait=15\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ "$(cat "$state/wifi-settle.conf")" = "seconds=15" ] || fail "wait=15 not written"
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=0 aggr=0 early=0 wait=15 navwait=20 spatial=0 spatialok=0" ] || fail "state after wait=15: $(fstate)"
# 0.8.5-rc2: 1 s is the default: wait=1 removes the file; an old seconds=1 file reads as 1.
printf 'tbt=1\nwait=1\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ ! -e "$state/wifi-settle.conf" ] || fail "wait=1 kept the file"
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "state after wait=1: $(fstate)"
echo 'seconds=1' > "$state/wifi-settle.conf"
keep
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "old seconds=1 file: $(fstate)"
echo 'seconds=99' > "$state/wifi-settle.conf"
keep
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "odd file shown: $(fstate)"
rm -f "$state/wifi-settle.conf"
# 0.7.18: Navigation start wait (navwait=3|5|10|20 -> nav-wait.conf ms=N000)
printf 'navwait=3\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ "$(cat "$state/nav-wait.conf")" = "ms=3000" ] || fail "navwait=3 not written"
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=3 spatial=0 spatialok=0" ] || fail "state after navwait=3: $(fstate)"
grep -q 'setting navwait=3: nav-wait.conf written' "$t/out.log" || fail "navwait log"
printf 'wait=5\nnavwait=10\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ "$(cat "$state/nav-wait.conf")" = "ms=10000" ] && [ "$(cat "$state/wifi-settle.conf")" = "seconds=5" ] || fail "navwait=10 with wait"
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=5 navwait=10 spatial=0 spatialok=0" ] || fail "state after navwait=10: $(fstate)"
for bad in 'navwait=1' 'navwait=0' 'navwait=3;rm' 'navwait=' 'navwait=30' 'navwait=03' 'wait=3' 'xnavwait=5'; do
    printf '%s\n' "$bad" > "$t/r/tmp/pcm4-flags-request"
    keep
    [ "$(cat "$state/nav-wait.conf")" = "ms=10000" ] || fail "bad navwait applied: $bad"
done
printf 'navwait=5\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ "$(cat "$state/nav-wait.conf")" = "ms=5000" ] || fail "navwait=5 not written"
printf 'navwait=20\nwait=1\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ ! -e "$state/nav-wait.conf" ] && [ ! -e "$state/wifi-settle.conf" ] || fail "navwait=20 kept the file"
grep -q 'setting navwait=20: nav-wait.conf removed' "$t/out.log" || fail "navwait remove log"
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "state after navwait=20: $(fstate)"
echo 'ms=4000' > "$state/nav-wait.conf"
keep
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "odd nav file shown: $(fstate)"
rm -f "$state/nav-wait.conf"
# 0.8.4: aggr=1|0 (Wi-Fi video bundling, off by default) -> wifi-video-aggr.enabled
[ ! -e "$state/wifi-video-aggr.enabled" ] || fail "video bundling on by default"
printf 'aggr=1\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ -f "$state/wifi-video-aggr.enabled" ] || fail "aggr=1 did not create the flag"
grep -q 'setting aggr=1: wifi-video-aggr.enabled created' "$t/out.log" || fail "aggr=1 log"
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=1 early=0 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "state after aggr=1: $(fstate)"
printf 'aggr=2\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ -f "$state/wifi-video-aggr.enabled" ] || fail "invalid aggr value applied"
printf 'aggr=0\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ ! -e "$state/wifi-video-aggr.enabled" ] || fail "aggr=0 kept the flag"
grep -q 'setting aggr=0: wifi-video-aggr.enabled removed' "$t/out.log" || fail "aggr=0 log"
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "state after aggr=0: $(fstate)"
# 0.8.5: early=1|0 (CarPlay before navigation, off by default) -> startup-before-navi.enabled
[ ! -e "$state/startup-before-navi.enabled" ] || fail "before navigation on by default"
printf 'early=1\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ -f "$state/startup-before-navi.enabled" ] || fail "early=1 did not create the flag"
grep -q 'setting early=1: startup-before-navi.enabled created' "$t/out.log" || fail "early=1 log"
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=1 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "state after early=1: $(fstate)"
printf 'early=x\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ -f "$state/startup-before-navi.enabled" ] || fail "invalid early value applied"
printf 'early=0\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ ! -e "$state/startup-before-navi.enabled" ] || fail "early=0 kept the flag"
grep -q 'setting early=0: startup-before-navi.enabled removed' "$t/out.log" || fail "early=0 log"
# Spatial audio: spatial=1|0 -> spatial-audio.enabled, only where region.conf enables it
[ ! -e "$state/spatial-audio.enabled" ] || fail "spatial audio on by default"
printf 'spatial=1\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ ! -e "$state/spatial-audio.enabled" ] || fail "spatial=1 taken without region.conf"
grep -q 'setting spatial=1 refused: not enabled for this firmware' "$t/out.log" || fail "spatial refusal log"
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "state after refused spatial=1: $(fstate)"
mkdir -p "$t/r/mnt/app/root/pcm4-wireless"
printf 'region=mu0815\nspatial_audio=off\n' > "$t/r/mnt/app/root/pcm4-wireless/region.conf"
printf 'spatial=1\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ ! -e "$state/spatial-audio.enabled" ] || fail "spatial=1 taken with spatial_audio=off"
: > "$state/spatial-audio.enabled"
keep
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=20 spatial=0 spatialok=0" ] || fail "left-over flag shown on an unverified firmware: $(fstate)"
rm -f "$state/spatial-audio.enabled"
printf 'region=mu1476\nspatial_audio=on\n' > "$t/r/mnt/app/root/pcm4-wireless/region.conf"
keep
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=20 spatial=0 spatialok=1" ] || fail "state with spatial available: $(fstate)"
printf 'spatial=1\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ -f "$state/spatial-audio.enabled" ] || fail "spatial=1 did not create the flag"
grep -q 'setting spatial=1: spatial-audio.enabled created' "$t/out.log" || fail "spatial=1 log"
[ "$(fstate)" = "vehicle=1 eap=1 motion=1 zoom=1 tbt=1 aggr=0 early=0 wait=1 navwait=20 spatial=1 spatialok=1" ] || fail "state after spatial=1: $(fstate)"
printf 'spatial=2\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ -f "$state/spatial-audio.enabled" ] || fail "invalid spatial value applied"
printf 'spatial=0\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ ! -e "$state/spatial-audio.enabled" ] || fail "spatial=0 kept the flag"
grep -q 'setting spatial=0: spatial-audio.enabled removed' "$t/out.log" || fail "spatial=0 log"
rm -f "$t/r/mnt/app/root/pcm4-wireless/region.conf"
# calibration: handed over to flash, restored to /tmp at boot; odd content refused
printf 'motion-calibration 1\nlong_scale=1.0 long_sign=+1\nn_long=40 n_lat=35\n' > "$t/r/tmp/pcm4-motion-calibration"
keep
cmp -s "$t/r/tmp/pcm4-motion-calibration" "$state/motion-calibration" || fail "calibration not kept"
grep -q 'motion calibration kept (3 lines)' "$t/out.log" || fail "calibration log"
printf 'motion-calibration 1\nx=/etc/passwd\n' > "$t/r/tmp/pcm4-motion-calibration"
keep
grep -q 'n_long=40' "$state/motion-calibration" || fail "odd calibration kept"
rm -f "$t/r/tmp/pcm4-motion-calibration"
keep
cmp -s "$state/motion-calibration" "$t/r/tmp/pcm4-motion-calibration" &&
    cmp -s "$state/motion-calibration" "$t/r/tmp/pcm4-motion-calibration.saved" || fail "calibration not restored"
# car name file for the daemon: current name, rename without restart, disabled -> removed
echo "PORSCHE BT 1A2B" > "$t/r/tmp/pcm4-bt-name"
echo "Cayenne" > "$t/r/tmp/pcm4-car-model"
keep
[ "$(cat "$t/r/ramdisk/var/run/pcm4-wireless/car-name")" = "PORSCHE BT 1A2B - Cayenne" ] || fail "car name file"
echo "Macan 1A2B" > "$t/r/tmp/pcm4-bt-name"
echo "Macan" > "$t/r/tmp/pcm4-car-model"
keep
[ "$(cat "$t/r/ramdisk/var/run/pcm4-wireless/car-name")" = "Macan 1A2B" ] || fail "renamed car name file"
grep -q 'car name for the daemon: 10 bytes' "$t/out.log" || fail "car name length log"
touch "$state/car-name.disabled"
keep
[ ! -e "$t/r/ramdisk/var/run/pcm4-wireless/car-name" ] || fail "car-name.disabled keeps the file"
grep -q 'Cayenne\|Macan\|1A2B' "$t/out.log" && fail "car name logged"
# once per boot: a second keeper while the lock exists returns at once
PCM4_WIRELESS_ROOT_PREFIX="$t/r" sh "$here/pcm4ac-iap2-align.sh" keep > "$t/second.log" 2>&1 || fail "second keeper"
[ ! -s "$t/second.log" ] || fail "second keeper ran"

# 10. Wired add-on (r5; 0.8.2): mm-ipod launcher link (a fake launcher with
# the real one's --pcm4-check / --pcm4-same contract).
rgd_case() {
    setup
    mv "$cfg" "$cfg.file"; ln -s "$cfg.file" "$cfg"
    mkdir -p "$t/r/mnt/app/armle/usr/sbin"
    printf 'MM-IPOD\n%s\n' "${1:-known}" > "$t/r/mnt/app/armle/usr/sbin/mm-ipod.file"
    ln -s "$t/r/mnt/app/armle/usr/sbin/mm-ipod.file" "$t/r/mnt/app/armle/usr/sbin/mm-ipod"
    cat > "$t/r/mnt/app/root/pcm4-wireless/pcm4-mm-ipod" <<'EOF'
#!/bin/sh
case "$1" in
--pcm4-check) grep -qx known "$2" && echo mm-ipod ;;
--pcm4-same) cmp -s "$2" "$3" ;;
*) exit 127 ;;
esac
EOF
    chmod 755 "$t/r/mnt/app/root/pcm4-wireless/pcm4-mm-ipod"
    : > "$t/r/mnt/app/root/pcm4-wireless/libpcm4-iap2-rgd.so"
}
mmi=$t/r/mnt/app/armle/usr/sbin/mm-ipod
rdir=$t/r/ramdisk/var/run/pcm4-iap2
rgd_case
run 2
cmp -s "$mmi" "$t/r/mnt/app/root/pcm4-wireless/pcm4-mm-ipod" || fail "launcher not linked over mm-ipod"
grep -qx known "$rdir/mm-ipod.stock" || fail "stock copy"
[ ! -f "$rdir/rgd.on" ] && [ ! -f "$rdir/rgd.rejected" ] || fail "rgd.on or rgd.rejected at a clean boot"
grep -q 'mm-ipod launcher active (route guidance on, USB phone address on' "$t/out.log" || fail "launcher log"
# rejection with the component: the overlay stays, the marker is kept, align not blamed
echo "msg IdentificationRejected" >> "$t/r/dev/shmem/iap2.log"
echo "rejected=1 component=0x0010" > "$rdir/rgd.rejected"
sleep 3
[ -f "$state/iap2-rgd.rejected" ] || fail "rgd rejection not kept"
[ ! -f "$state/iap2-usbid.rejected" ] || fail "usbid kept for the rgd rejection"
[ ! -f "$state/iap2-align.rejected" ] && [ ! -f "$state/iap2-a19.rejected" ] || fail "align blamed for the rgd rejection"
cmp -s "$cfg" "$overlay" || fail "overlay removed for the rgd rejection"
grep -q "wired add-on's additions; the overlay stays" "$t/out.log" || fail "rgd rejection log"
# second rejection with 0x4E0E: kept as well, still not the overlay's
echo "msg IdentificationRejected" >> "$t/r/dev/shmem/iap2.log"
echo "rejected=2" > "$rdir/usbid.rejected"
sleep 3
[ -f "$state/iap2-usbid.rejected" ] || fail "usbid rejection not kept"
[ ! -f "$state/iap2-align.rejected" ] && [ ! -f "$state/iap2-a19.rejected" ] || fail "align blamed for the usbid rejection"
cmp -s "$cfg" "$overlay" || fail "overlay removed for the usbid rejection"
# a third rejection (nothing of ours left) is the overlay's
echo "msg IdentificationRejected" >> "$t/r/dev/shmem/iap2.log"
sleep 3
[ -f "$state/iap2-a19.rejected" ] || fail "third rejection not the overlay's"
stop
# next boot after the route guidance rejection: link, route guidance off
rm -f "$state/iap2-a19.rejected" "$state/iap2-usbid.rejected"
rgd_case
echo "rejected=1 component=0x0010" > "$state/iap2-rgd.rejected"
run 2
cmp -s "$mmi" "$t/r/mnt/app/root/pcm4-wireless/pcm4-mm-ipod" || fail "no link after iap2-rgd.rejected"
grep -q 'rejected=1' "$rdir/rgd.rejected" || fail "rgd.rejected not copied for the preload"
grep -q 'route guidance off (iap2-rgd.rejected' "$t/out.log" || fail "route guidance off log"
# one rejection now is 0x4E0E's: kept, overlay stays
echo "msg IdentificationRejected" >> "$t/r/dev/shmem/iap2.log"
echo "rejected=1" > "$rdir/usbid.rejected"
sleep 3
[ -f "$state/iap2-usbid.rejected" ] && [ ! -f "$state/iap2-a19.rejected" ] || fail "usbid rejection after the rgd one"
stop
# next boot after the 0x4E0E rejection: no link
rm -f "$state/iap2-a19.rejected"
rgd_case
touch "$state/iap2-usbid.rejected"
run 2
grep -qx known "$mmi" || fail "link despite iap2-usbid.rejected"
grep -q 'rejected it earlier' "$t/out.log" || fail "usbid rejected log"
stop
# the tbt switch no longer touches the link or the preload
rgd_case
touch "$state/cluster-tbt.disabled"
run 2
cmp -s "$mmi" "$t/r/mnt/app/root/pcm4-wireless/pcm4-mm-ipod" && [ ! -f "$rdir/rgd.on" ] || fail "switch off at boot"
grep -q 'route guidance on' "$t/out.log" || fail "switch off changed route guidance"
stop
printf 'tbt=1\n' > "$t/r/tmp/pcm4-flags-request"
keep
[ ! -f "$rdir/rgd.on" ] || fail "keeper made rgd.on"
# unknown mm-ipod size, kill switch: stock path untouched
rgd_case other
run 2
grep -qx other "$mmi" && [ ! -f "$rdir/mm-ipod.stock" ] || fail "unknown mm-ipod overlaid"
grep -q 'not the known size; stock' "$t/out.log" || fail "unknown size log"
stop
rgd_case
touch "$state/iap2-rgd.disabled"
run 2
grep -qx known "$mmi" || fail "link despite iap2-rgd.disabled"
stop

# 8. No command the unit lacks (cmp date printf rmdir tr), outside comments and awk programs.
if sed -e 's/#.*$//' "$here/pcm4ac-iap2-align.sh" | grep -v "awk\|^ *[A-Z{}]" |
        grep -E '(^|[^a-zA-Z_.-])(cmp|date|printf|rmdir|tr)( |$)' >/dev/null; then
    fail "unavailable command in pcm4ac-iap2-align.sh"
fi

echo "test_iap2_align: EAP line, motion types, staged rejection (A19 -> A18 -> stock), kill switch, no-[eap] stock, car name (Bluetooth name, factory name - family), unit commands, no secrets logged, A21 keeper (settings, calibration, car name), wired add-on launcher (link, two-step rejection, switch independent, unknown size) PASS"
