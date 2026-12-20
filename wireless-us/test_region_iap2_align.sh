#!/bin/sh
# Runs test_cn_iap2_align.sh against each region's real stock /etc/mm/iap2.cfg
# (extracted from the efs-system image into private/analysis/region-iap2 and
# pinned by iap2_cfg_stock_sha256 in regions/<region>.conf). Skips a region
# whose extract is not in this checkout.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
extracts=${REGION_IAP2_DIR:-$here/../private/analysis/region-iap2}
ran=0
for conf in "$here"/regions/*.conf; do
    region=$(sed -n 's/^region=//p' "$conf")
    [ -n "$region" ] || continue
    [ "$(sed -n 's/^iap2_align=//p' "$conf")" = on ] || { echo "$region: iap2_align off, skipped"; continue; }
    want=$(sed -n 's/^iap2_cfg_stock_sha256=//p' "$conf")
    cfg=$extracts/$region-iap2.cfg
    [ -f "$cfg" ] || { echo "$region: no stock extract, skipped"; continue; }
    got=$(shasum -a 256 "$cfg" 2>/dev/null || sha256sum "$cfg")
    [ "${got%% *}" = "$want" ] || { echo "FAIL: $region stock iap2.cfg is not $want"; exit 1; }
    out=$(IAP2_STOCK_FIXTURE=$cfg sh "$here/test_cn_iap2_align.sh") || { echo "$out"; echo "FAIL: $region"; exit 1; }
    echo "$region (stock ${want%"${want#????????}"}): $out"
    ran=$((ran + 1))
done
[ "$ran" -gt 0 ] || { echo "FAIL: no region ran"; exit 1; }
