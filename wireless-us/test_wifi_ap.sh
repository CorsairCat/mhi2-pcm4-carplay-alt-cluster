#!/bin/sh
# Host test for pcm4ac-wifi-ap.sh and pcm4ac-start-ap.sh (0.7.3). A fake uaputl
# records its arguments; "ln -sf" stands in for the QNX link "ln -sP".
set -eu
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
fail() { echo "FAIL: $*"; exit 1; }

setup() {
    rm -rf "$t/r" "$t/calls"
    mkdir -p "$t/r/mnt/app/root/pcm4-wireless" "$t/r/mnt/persist/pcm4-wireless" \
        "$t/r/ramdisk/var/run/pcm4-wireless" "$t/r/eso/telephone"
    cp "$here/pcm4ac-wifi-ap.sh" "$here/pcm4ac-start-ap.sh" "$here/pcm4ac-start-ap.stock" "$t/r/mnt/app/root/pcm4-wireless/"
    cp "$here/pcm4ac-start-ap.stock" "$t/stock-start-ap.sh"
    ln -sf "$t/stock-start-ap.sh" "$t/r/eso/telephone/start-ap.sh"
    cat > "$t/uaputl" <<EOF
#!/bin/sh
echo "\$*" >> "$t/calls"
case "\$1" in
    sys_cfg_bss_status) cat "$t/bss" 2>/dev/null || echo "BSS status = stopped" ;;
    aggrpriotbl) case "\$*" in *" 3 255 4 255 5 255 "*) [ -f "$t/refuse" ] && { echo "ERR: priority table failed"; exit 1; } ;; esac
                 [ "\$#" -eq 1 ] && echo "AMPDU/AMSDU priority table: 2 255 0 255 1 255 3 255 4 255 5 255 255 255 255 255" ;;
    sys_cfg_tx_power) echo "Tx power = 8 dBm" ;;
    sys_cfg_80211d) echo "State: enabled"; echo "Country: CN" ;;
    sta_list) cat "$t/sta" 2>/dev/null || echo "Number of STA = 0" ;;
    sys_info) echo "mac 00:11:22:33:44:55" ;;
    *) echo "\$1 ok 00:11:22:33:44:55" ;;
esac
exit 0
EOF
    chmod 755 "$t/uaputl"
}

run() {
    PCM4_WIRELESS_ROOT_PREFIX="$t/r" PCM4_WIFI_AP_LINK="ln -sf" PCM4_UAPUTL="$t/uaputl" \
        PCM4_WIFI_AP_ONCE=1 sh "$t/r/mnt/app/root/pcm4-wireless/pcm4ac-wifi-ap.sh" "$@" > "$t/out" 2>&1
}

# 1. Stock script, hotspot not started: overlay laid; running it sets our table.
setup
run start
grep -q "overlay active" "$t/out" || { cat "$t/out"; fail "overlay not laid"; }
cmp -s "$t/r/eso/telephone/start-ap.sh" "$here/pcm4ac-start-ap.sh" || fail "target is not ours"
rm -f "$t/calls"
PCM4_UAPUTL="$t/uaputl" PCM4_WIFI_AP_LOG="$t/aplog" bash "$t/r/eso/telephone/start-ap.sh" 0 /tmp/uaputl.cfg
grep -qx "aggrpriotbl 2 255 0 255 1 255 3 255 4 255 5 255 255 255 255 255" "$t/calls" || fail "video table not sent"
grep -q "sys_config /tmp/uaputl.cfg" "$t/calls" || fail "stock config step missing"
grep -q "coex_config /eso/telephone/coex.cfg" "$t/calls" || fail "stock coex step missing"
grep -q "ed_mac_enable" "$t/calls" && fail "listen-before-talk ran with param 0"
grep -q "video aggregation table set" "$t/aplog" || fail "overlay did not log"
# Every stock command line is in ours, in the same order (uaputl as $U); the
# stock table line comes last, after our refused-table fallback.
sed -n '/^[^#]/s#/mnt/app/armle/sbin/uaputl#$U#gp' "$here/pcm4ac-start-ap.stock" > "$t/stock-cmds"
grep -v '^[[:space:]]*#' "$here/pcm4ac-start-ap.sh" | awk 'NR == FNR { want[++n] = $0; next }
    $0 == want[i + 1] { i++ } END { if (i != n) { print "missing: " want[i + 1]; exit 1 } }' "$t/stock-cmds" - ||
    fail "overlay lost a stock step"
grep -c "^[^#]*aggrpriotbl" "$here/pcm4ac-start-ap.stock" | grep -qx 1 || fail "stock table line count"

# 2. Firmware refuses our table: the stock table is set.
rm -f "$t/calls"; : > "$t/refuse"
PCM4_UAPUTL="$t/uaputl" PCM4_WIFI_AP_LOG="$t/aplog" bash "$t/r/eso/telephone/start-ap.sh" 1 /tmp/uaputl.cfg
grep -qx "aggrpriotbl 2 255 0 255 1 255 3 255 255 255 255 255 255 255 255 255" "$t/calls" || fail "no stock fallback"
grep -q "ed_mac_enable" "$t/calls" || fail "listen-before-talk missing with param 1"
grep -q "refused; stock table" "$t/aplog" || fail "refusal not logged"

# 3. Second start in the same boot: no second link.
run start
grep -q "already ours" "$t/out" || fail "second start not recognised"

# 4. Unknown start-ap.sh: left alone.
setup
echo "# changed" >> "$t/stock-start-ap.sh"
run start
grep -q "not the known stock script" "$t/out" || fail "unknown script not refused"
[ "$(readlink "$t/r/eso/telephone/start-ap.sh")" = "$t/stock-start-ap.sh" ] || fail "unknown script replaced"

# 5. Kill switch.
setup
: > "$t/r/mnt/persist/pcm4-wireless/wifi-ap.disabled"
run start
grep -q "wifi-ap.disabled" "$t/out" || fail "kill switch ignored"
[ "$(readlink "$t/r/eso/telephone/start-ap.sh")" = "$t/stock-start-ap.sh" ] || fail "kill switch replaced"

# 6. Hotspot already started: logged, snapshot read-only, no MAC printed.
setup
echo "BSS status = started" > "$t/bss"
run start
grep -q "hotspot already started before the overlay" "$t/out" || fail "late overlay not logged"
grep -q "sys_cfg_tx_power: Tx power = 8 dBm" "$t/out" || { cat "$t/out"; fail "tx power not logged"; }
grep -q "sys_cfg_80211d: State: enabled | Country: CN" "$t/out" || fail "80211d not logged"
grep -q "00:11:22" "$t/out" && fail "MAC printed"
grep -q "<mac>" "$t/out" || fail "MAC not replaced"
# Every snapshot call has no argument (GET only).
grep -vE "^(sys_cfg_bss_status|sys_config .*|deepsleep 0|coex_config /eso/.*|aggrpriotbl 2 .*)$" "$t/calls" |
    awk 'NF != 1 { print; bad = 1 } END { exit bad }' || fail "a snapshot command had arguments"

# 7. Station parser: count and signal only.
cat > "$t/sta" <<'EOF'
Number of STA = 2

STA 1 information:
=====================
MAC Address: aa:bb:cc:dd:ee:ff
Power mfg status: power save
Rssi : -45 dBm

STA 2 information:
=====================
MAC Address: 11:22:33:44:55:66
Power mfg status: active
Rssi : -61 dBm
EOF
PCM4_UAPUTL="$t/uaputl" PCM4_WIFI_AP_POLL=1 PCM4_WIFI_AP_JOIN_DELAY=0 PCM4_WIFI_AP_START_WAIT=0 \
    PCM4_WIRELESS_ROOT_PREFIX="$t/r" PCM4_WIFI_AP_LINK="ln -sf" \
    sh "$t/r/mnt/app/root/pcm4-wireless/pcm4ac-wifi-ap.sh" start > "$t/out" 2>&1 &
pid=$!
sleep 3
kill "$pid" 2>/dev/null || :
wait "$pid" 2>/dev/null || :
grep -q "phones on the hotspot: 2, signal dBm: -45,-61" "$t/out" || { cat "$t/out"; fail "station line"; }
grep -q "20s after\|0s after a phone joined" "$t/out" || fail "no snapshot after join"
grep -qiE "aa:bb|11:22:33" "$t/out" && fail "station MAC printed"

# 7b. 0.7.15: a signal-only change inside the window is not logged again;
# a change in the number of phones is logged at once.
printf 'Number of STA = 1\nMAC Address: aa:bb:cc:dd:ee:ff\nRssi : -40 dBm\n' > "$t/sta"
PCM4_UAPUTL="$t/uaputl" PCM4_WIFI_AP_POLL=1 PCM4_WIFI_AP_JOIN_DELAY=0 PCM4_WIFI_AP_START_WAIT=0 \
    PCM4_WIFI_AP_SIGNAL_EVERY=100 PCM4_WIRELESS_ROOT_PREFIX="$t/r" PCM4_WIFI_AP_LINK="ln -sf" \
    sh "$t/r/mnt/app/root/pcm4-wireless/pcm4ac-wifi-ap.sh" start > "$t/out" 2>&1 &
pid=$!
sleep 2
printf 'Number of STA = 1\nMAC Address: aa:bb:cc:dd:ee:ff\nRssi : -55 dBm\n' > "$t/sta"
sleep 2
printf 'Number of STA = 2\nMAC Address: aa:bb:cc:dd:ee:ff\nRssi : -55 dBm\nMAC Address: 11:22:33:44:55:66\nRssi : -60 dBm\n' > "$t/sta"
sleep 2
kill "$pid" 2>/dev/null || :
wait "$pid" 2>/dev/null || :
grep -q "signal dBm: -55$" "$t/out" && { cat "$t/out"; fail "signal-only change logged inside the window"; }
grep -q "phones on the hotspot: 1, signal dBm: -40" "$t/out" || { cat "$t/out"; fail "first station line"; }
grep -q "phones on the hotspot: 2, signal dBm: -55,-60" "$t/out" || { cat "$t/out"; fail "count change not logged"; }

# 9. 0.8.0 uaputl overlay: a known stock build gets its patched copy linked over
# the stock path for this boot, and the hotspot marker starts with the state.
uap_setup() {
    setup
    rm -f "$t/bss"
    mkdir -p "$t/r/mnt/app/armle/sbin"
    printf '#!/bin/sh\necho stock "$@"\n' > "$t/stock-uaputl"
    printf '#!/bin/sh\ncase "$1" in sys_cfg_bss_status) echo "BSS status = stopped" ;; esac\n' > "$t/patched-uaputl"
    chmod 755 "$t/stock-uaputl" "$t/patched-uaputl"
    cp "$t/stock-uaputl" "$t/r/mnt/app/armle/sbin/uaputl"
    stock_sha=$(shasum -a 256 "$t/stock-uaputl" | cut -c1-64)
    patched_sha=$(shasum -a 256 "$t/patched-uaputl" | cut -c1-64)
    short=$(echo "$stock_sha" | cut -c1-8)
    mkdir -p "$t/r/mnt/app/root/pcm4-wireless/uaputl/$short"
    cp "$t/patched-uaputl" "$t/r/mnt/app/root/pcm4-wireless/uaputl/$short/uaputl"
    builds="0000000000000000000000000000000000000000000000000000000000000000:1111111111111111111111111111111111111111111111111111111111111111 $stock_sha:$patched_sha"
}
uap_run() {
    PCM4_UAPUTL_BUILDS="$builds" run start
}
uap_setup
uap_run
grep -q "uaputl overlay active (build $short; hotspot marker stopped)" "$t/out" || { cat "$t/out"; fail "uaputl overlay not laid"; }
cmp -s "$t/r/mnt/app/armle/sbin/uaputl" "$t/patched-uaputl" || fail "uaputl target is not the patched copy"
[ "$(cat "$t/r/ramdisk/var/run/pcm4-wireless/hotspot")" = stopped ] || fail "marker not written"
uap_run
grep -q "uaputl already ours this boot" "$t/out" || fail "second start relinked uaputl"
# Kill switch.
uap_setup
touch "$t/r/mnt/persist/pcm4-wireless/uaputl-marker.disabled"
uap_run
grep -q "uaputl-marker.disabled: stock uaputl kept" "$t/out" || fail "uaputl kill switch ignored"
cmp -s "$t/r/mnt/app/armle/sbin/uaputl" "$t/stock-uaputl" || fail "kill switch still linked"
# Unknown stock build.
uap_setup
echo "# other build" >> "$t/r/mnt/app/armle/sbin/uaputl"
uap_run
grep -q "not a known stock build" "$t/out" || fail "unknown uaputl not refused"
[ -e "$t/r/ramdisk/var/run/pcm4-wireless/hotspot" ] && fail "marker written without overlay"
# Patched copy that does not answer: stock kept.
uap_setup
printf '#!/bin/sh\nexit 1\n' > "$t/patched-uaputl"
patched_sha=$(shasum -a 256 "$t/patched-uaputl" | cut -c1-64)
cp "$t/patched-uaputl" "$t/r/mnt/app/root/pcm4-wireless/uaputl/$short/uaputl"
builds="$stock_sha:$patched_sha"
uap_run
grep -q "patched uaputl did not answer a status query; stock kept" "$t/out" || { cat "$t/out"; fail "silent patched uaputl linked"; }
cmp -s "$t/r/mnt/app/armle/sbin/uaputl" "$t/stock-uaputl" || fail "silent copy linked"

# 8. Shell tools the unit lacks.
for f in pcm4ac-wifi-ap.sh pcm4ac-start-ap.sh; do
    grep -v '^[[:space:]]*#' "$here/$f" | grep -nwE 'cmp|printf|tr|date|rmdir' && fail "$f uses a missing tool"
done
echo "wifi-ap PASS"
