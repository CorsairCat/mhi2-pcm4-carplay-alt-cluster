#!/bin/sh
# Called on MMX by the Stage7 GEM action. Output goes to the existing SD logger.
set -eu
verify=$1
radio=/mnt/app/armle/sbin/uaputl
if ! "$verify" /mnt/app/eso/lib/libairplay.so bd0fff7f7345d58493611d637bd6bce6362ca01d3b44c5be1e320c4f5c9c3c9c ||
   ! "$verify" "$radio" e0bf19668b3a300d2591462c94415fce9f7b82684d5fc8509d1ae4e380634d0e; then
    echo 'US MU1476 AirPlay or radio utility identity differs. Radio queries skipped.' >&2
    exit 2
fi

echo 'US MU1476 wireless baseline'
result=0
radio_query() {
    echo "--- Radio $1"
    status=0
    output=$("$radio" "$1" 2>&1) || status=$?
    awk '
        /^[[:space:]]*(System information|Firmware|FW |Hardware|HW |Chip|Channel|Band|BSS status|Index \[|Management Subtype Mask|Querying custom IE|ERR)/ {
            gsub(/([[:xdigit:]][[:xdigit:]][:-]){5}[[:xdigit:]][[:xdigit:]]/, "[address]")
            print
        }
    ' <<EOF
$output
EOF
    if [ "$status" -ne 0 ]; then
        echo "Radio query failed (exit $status)"
        result=1
    fi
}
radio_query sys_info
radio_query sys_cfg_bss_status
radio_query sys_cfg_channel_ext
radio_query sys_cfg_custom_ie

echo '--- Interfaces'
for interface in uap0 mlan0 carplay0; do
    if output=$(ifconfig "$interface" 2>/dev/null); then
        awk '/^[^[:space:]]|^[[:space:]]+(media:|status:)/' <<EOF
$output
EOF
    else
        echo "$interface unavailable"
    fi
done

echo '--- Relevant processes'
if output=$(pidin ar); then
    awk '
        $2 ~ /(^|\/)(io-sdiorm-mib2|btstack|bluetooth|iap|mdnsd|dio_manager|smartphone_integrator)$/ {print $1, $2}
    ' <<EOF
$output
EOF
else
    result=1
fi

echo '--- Active PF inbound rules for uap0'
if output=$(/mnt/app/armle/sbin/pfctl -sr 2>&1); then
    awk '/^(pass|block|anchor).* in .*on uap0([[:space:]]|$)/' <<EOF
$output
EOF
else
    echo 'Active PF rules unavailable'
    result=1
fi
exit "$result"
