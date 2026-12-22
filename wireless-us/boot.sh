#!/bin/sh
# Called by the two installed service dispatchers. The decision lives in RAM.
set -eu
export PATH=/proc/boot:/bin:/usr/bin:/sbin:/usr/sbin:/mnt/app/armle/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin:${PATH:-}
root=${PCM4_WIRELESS_ROOT_PREFIX:-}/mnt/app/root/pcm4-wireless
state=${PCM4_WIRELESS_ROOT_PREFIX:-}/mnt/persist/pcm4-wireless
ram=${PCM4_WIRELESS_ROOT_PREFIX:-}/ramdisk/var/run/pcm4-wireless
service=$1
shift
case "$service" in btstack|smartphone_integrator) ;; *) exit 2 ;; esac
bootcard=${ram%/*}/pcm4-bootcard

# 0.6.5: the boot-time SD card check (pcm4-bootcard.sh: pcm4-restore.txt or
# pcm4-log.txt) runs once per boot as its own detached process (low
# priority), started by whichever service gets here first; the RAM marker
# $bootcard (a sibling of $ram, which is the boot-claim lock) keeps the second
# dispatcher from starting another. Nothing in the boot path waits for it.
start_bootcard() {
    [ -f "$root/pcm4-bootcard.sh" ] && [ -d "${ram%/*}" ] || return 0
    mkdir "$bootcard" 2>/dev/null || return 0
    if command -v nice >/dev/null 2>&1; then
        ( nice -n 10 sh "$root/pcm4-bootcard.sh" </dev/null >/dev/null 2>&1 & ) || :
    else
        ( sh "$root/pcm4-bootcard.sh" </dev/null >/dev/null 2>&1 & ) || :
    fi
}
start_bootcard || :

# 0.6.13 boot timing: when each stock service is handed over (the directory's
# time; the unit has no date command). The HMI logs it once after startup
# (Pcm4acSmiProbe.bootTiming). Only when the RAM folder exists; never fails.
mark_started() {
    [ -d "$ram" ] || return 0
    mkdir "$ram/started.$service" 2>/dev/null || :
}

commit_boot() {
    # Either the preflight takes ownership or a service that timed out
    # selects wired for both. Late preflight can only leave an empty anchor.
    if mkdir "$ram/commit" 2>/dev/null; then
        if [ "$1" = wireless ] && [ ! -f "$state/resetting" ]; then
            : > "$ram/active"
        fi
        : > "$ram/decided"
    fi
}

# Every boot, before the wireless runtime may start: the unit's firmware files
# must still be exactly the ones this payload's profile was built for (each
# file of identity.manifest present with a listed sha256). Anything else, such
# as a firmware update, keeps this boot stock/wired and logs which file differs.
identity_holds() {
    [ -f "$root/identity.manifest" ] || {
        echo 'Identity: no identity.manifest in the payload. Staying wired.' >> "$ram/runtime.log"
        return 1
    }
    [ -f "$root/identity-check.sh" ] || {
        echo 'Identity: no identity-check.sh in the payload. Staying wired.' >> "$ram/runtime.log"
        return 1
    }
    : > "$ram/identity.running"
    verify=$root/pcm4-verify
    ident_prefix=${PCM4_WIRELESS_ROOT_PREFIX:-}
    ident_cache=$ram/identity.digests
    : > "$ident_cache"
    . "$root/identity-check.sh"
    # 0.6.13: the full check hashes about 20 firmware files (9-11 s, holding
    # both stock services). When every size and the manifest are unchanged
    # since the last full check that held, the firmware is the same.
    ident_saved=$state/identity.sizes
    ident_now=
    if command -v ident_sizes >/dev/null 2>&1; then
        ident_now=$(ident_sizes "$root/identity.manifest" 2>/dev/null) || ident_now=
    fi
    if [ -n "$ident_now" ] && [ -f "$ident_saved" ] &&
        [ "$(cat "$ident_saved" 2>/dev/null)" = "$ident_now" ]; then
        echo "Identity: firmware file sizes and profile unchanged since the last full check; hash skipped." >> "$ram/runtime.log"
        rm -f "$ident_cache" "$ram/identity.running"
        return 0
    fi
    identity_start=${SECONDS:-}
    if ident_profile "$root/identity.manifest" > "$ram/identity.txt" 2>&1; then
        identity_result=0
    else
        identity_result=1
    fi
    identity_end=${SECONDS:-}
    identity_took=
    [ -z "$identity_start" ] || [ -z "$identity_end" ] ||
        identity_took=" in $((identity_end - identity_start)) s"
    rm -f "$ident_cache"
    if [ "$identity_result" = 0 ]; then
        echo "Identity: all firmware files match this payload's profile$identity_took." >> "$ram/runtime.log"
        # Saved only after a full check held; a later boot with the same sizes skips the hash.
        if [ -n "$ident_now" ]; then
            { echo "$ident_now" > "$ident_saved.tmp" && mv -f "$ident_saved.tmp" "$ident_saved"; } 2>/dev/null ||
                rm -f "$ident_saved.tmp" 2>/dev/null || :
        fi
    else
        rm -f "$ident_saved" 2>/dev/null || :
        {
            echo "Identity: firmware files differ from this payload's profile$identity_took. Staying wired (stock)."
            grep -v '^match ' "$ram/identity.txt" || :
        } >> "$ram/runtime.log"
    fi
    rm -f "$ram/identity.running"
    return "$identity_result"
}

claim_boot() {
    [ -d "$state" ] && [ -d "${ram%/*}" ] || return 1
    if mkdir "$ram" 2>/dev/null; then
        wanted=0
        if [ -f "$state/enabled" ]; then
            wanted=1
            if [ -f "$root/cn-firewall-saved.sh" ]; then
                if : > "$ram/firewall.saved"; then
                    echo 'Firewall mode for this boot: saved profiles.' >> "$ram/runtime.log"
                else
                    wanted=0
                fi
            fi
        elif [ -f "$state/trial.pending" ] &&
            mv -f "$state/trial.pending" "$state/trial.consumed" && sync; then
            wanted=1
        fi
        if [ "$wanted" = 1 ] && ! identity_holds; then
            wanted=0
        fi
        if [ -f "$root/pcm4ac-firewall.sh" ]; then
            if [ "$wanted" = 1 ] && [ ! -f "$state/resetting" ] &&
                [ -x "$root/wireless/btstack" ] && [ -x "$root/wireless/smartphone_integrator" ] &&
                [ -x "$root/si_startup" ] && [ -x "$root/runtime.sh" ] &&
                sh "$root/pcm4ac-firewall.sh" prepare >> "$ram/runtime.log" 2>&1; then
                commit_boot wireless
            else
                commit_boot wired
            fi
        elif [ "$wanted" = 1 ]; then
            : > "$ram/active"
        fi
        [ -f "$root/pcm4ac-firewall.sh" ] || : > "$ram/decided"
    else
        wait_limit=5
        if [ -f "$root/saved-readback.sh" ] &&
            { [ ! -f "$root/cn-firewall-saved.sh" ] || [ -f "$state/enabled" ]; }; then
            # Saved PF prepare runs up to two attempts of a 3 s root read and a
            # 3 s anchor read, with a 1 s pause (13 s). Leave time to publish.
            wait_limit=15
        fi
        elapsed=0
        while [ ! -f "$ram/decided" ] && [ "$elapsed" -lt "$wait_limit" ]; do
            sleep 1
            elapsed=$((elapsed + 1))
            # The peer is still hashing the firmware identity files: wait
            # for it (bounded), its answer decides both services.
            if [ -f "$ram/identity.running" ] && [ "$wait_limit" -lt 90 ]; then
                wait_limit=$((wait_limit + 1))
            fi
        done
        # 0.6.3: how long this stock service was held (black-screen timing).
        echo "Boot: $service held ${elapsed}s for the boot decision." >> "$ram/runtime.log" 2>/dev/null || :
        if [ -f "$root/pcm4ac-firewall.sh" ] && [ ! -f "$ram/decided" ]; then
            echo "Peer boot decision still pending after ${wait_limit}s. Attempting wired fallback." >> "$ram/runtime.log" || :
            commit_boot wired
            [ -f "$ram/decided" ] || sleep 1
        fi
    fi
    [ -f "$ram/decided" ] && [ -f "$ram/active" ] && [ ! -f "$state/resetting" ]
}

# Wired iAP2 alignment (A18): once per boot, in wired and wireless boots alike.
# It only overlays the stock mm-ipod config for this boot; see pcm4ac-iap2-align.sh.
start_iap2_align() {
    [ "$service" = smartphone_integrator ] && [ -f "$root/pcm4ac-iap2-align.sh" ] && [ -d "$ram" ] || return 0
    # Region switch (pcm4-wireless/region.conf from package_region.py).
    ! grep -q '^iap2_align=off$' "$root/region.conf" 2>/dev/null || return 0
    mkdir "$ram/iap2-align-started" 2>/dev/null || return 0
    sh "$root/pcm4ac-iap2-align.sh" start </dev/null >> "$ram/iap2-align.log" 2>&1 &
}

# 0.7.3 hotspot (pcm4ac-wifi-ap.sh): once per wireless boot, in the
# background, before connectionmanager first starts the hotspot (about 6 s
# later): the start-ap.sh overlay (video aggregation table), then a read-only
# Wi-Fi state log. Never waited for.
start_wifi_ap() {
    [ -f "$root/pcm4ac-wifi-ap.sh" ] && [ -d "$ram" ] || return 0
    mkdir "$ram/wifi-ap-started" 2>/dev/null || return 0
    if command -v nice >/dev/null 2>&1; then
        ( nice -n 10 sh "$root/pcm4ac-wifi-ap.sh" start </dev/null >> "$ram/wifi-ap.log" 2>&1 & ) || :
    else
        ( sh "$root/pcm4ac-wifi-ap.sh" start </dev/null >> "$ram/wifi-ap.log" 2>&1 & ) || :
    fi
}

booted=0
if claim_boot; then
    booted=1
    start_wifi_ap || :
fi
start_iap2_align || :
if [ "$booted" = 1 ]; then
    case "$service" in
        btstack) candidate=$root/wireless/btstack ;;
        smartphone_integrator)
            candidate=$root/si_startup
            # SI records the phones and the wireless daemon dials them from
            # the same policy store; without this SI used its built-in
            # /mnt/persist/carplay path and the daemon never saw a phone.
            policy=$state/wireless_policy.conf
            legacy=${PCM4_WIRELESS_ROOT_PREFIX:-}/mnt/persist/carplay/wireless_policy.conf
            if [ ! -f "$policy" ] && [ -f "$legacy" ]; then
                cp "$legacy" "$policy.tmp" 2>/dev/null && chmod 600 "$policy.tmp" &&
                    mv "$policy.tmp" "$policy" || rm -f "$policy.tmp"
            fi
            export CARPLAY_SI_POLICY_PATH="$policy"
            if [ -x "$candidate" ] && [ -x "$root/runtime.sh" ] &&
                mkdir "$ram/runtime-started" 2>/dev/null; then
                "$root/runtime.sh" </dev/null >> "$ram/runtime.log" 2>&1 &
            fi
            ;;
    esac
    if [ -x "$candidate" ]; then
        mark_started
        [ "$#" -ne 0 ] || exec "$candidate"
        exec "$candidate" "$@"
    fi
fi

mark_started
[ "$#" -ne 0 ] || exec "$root/wired/$service"
exec "$root/wired/$service" "$@"
