# Shared by the GEM actions and the on-unit wireless scripts.
# cn-firewall-saved.sh: a pre-0.5 install-only layout; no current card or
# install has it, so the second test is true on every current unit.
saved_firewall_active() {
    [ -f "$root/saved-readback.sh" ] &&
        { [ ! -f "$root/cn-firewall-saved.sh" ] || [ -f "$ram/firewall.saved" ]; }
}

# 0.7.0 renamed the installed files from cn-* to pcm4ac-*. A card meeting an
# install made by an older card (upgrade, reset, Collect logs) reads that
# install's own name: installed_file firewall.sh -> $root/pcm4ac-firewall.sh,
# or $root/cn-firewall.sh when only that one exists.
installed_file() {
    if [ ! -f "$root/pcm4ac-$1" ] && [ -f "$root/cn-$1" ]; then
        echo "$root/cn-$1"
    else
        echo "$root/pcm4ac-$1"
    fi
}

files_match() {
    [ -f "$1" ] && [ -f "$2" ] || return 1
    if [ -z "${PCM4_WIRELESS_ROOT_PREFIX:-}" ]; then
        # Older wired reference cards have the single-file verifier.
        result=0
        "$verify" --same "$1" "$2" 2>/dev/null || result=$?
        [ "$result" = 2 ] || return "$result"
        first_digest=$("$verify" "$1") || return 1
        [ "${#first_digest}" -eq 64 ] || return 1
        "$verify" "$2" "$first_digest" >/dev/null 2>&1
    else
        first_digest=$(shasum -a 256 "$1") || return 1
        second_digest=$(shasum -a 256 "$2") || return 1
        [ "${first_digest%% *}" = "${second_digest%% *}" ]
    fi
}

card_stamp() {
    if [ -n "${PCM4_WIRELESS_ROOT_PREFIX:-}" ]; then
        echo test
    else
        stamp=$("$card/../pcm4ac-kit/pcm4tools.exe" stamp 2>/dev/null) || stamp=
        case $stamp in ''|*[!0-9-]*) stamp=boot ;; esac
        echo "$stamp"
    fi
}
