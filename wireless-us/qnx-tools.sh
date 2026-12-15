# Shared by the GEM actions and the on-unit wireless scripts.
saved_firewall_active() {
    [ -f "$root/saved-readback.sh" ] &&
        { [ ! -f "$root/cn-firewall-saved.sh" ] || [ -f "$ram/firewall.saved" ]; }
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
        stamp=$("$card/../pcm4-tests/pcm4tools.exe" stamp 2>/dev/null) || stamp=
        case $stamp in ''|*[!0-9-]*) stamp=boot ;; esac
        echo "$stamp"
    fi
}
