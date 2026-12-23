# Exact firmware identity of one region profile. Sourced by pcm4-select/select.sh
# (every GEM action of the universal card) and by boot.sh (every boot, before
# the wireless runtime starts). A profile applies only when every row of its
# identity.manifest holds; a region or train name never selects a profile.
#
# identity.manifest rows: KIND PATH SHA256[,SHA256...]
#   need  PATH must be a regular file whose sha256 is listed.
#   opt   PATH may be absent; if present it must be a regular file whose
#         sha256 is listed (our installed files and the saved wired copies).
#   hmi   As need, for the HMI JXE: /mnt/app/eso/hmi/lsd/lsd.jxe replaces
#         PATH when development_activated is set (as wired/complete.sh does).
#   iap2  As need, for the stock iap2.cfg: while pcm4ac-iap2-align.sh has laid
#         its per-boot overlay, its saved stock copy is checked instead.
#   ipod  As need, for mm-ipod: while the r5 per-boot link makes PATH read as
#         our launcher (pcm4-wireless/pcm4-mm-ipod), the RAM copy of the stock
#         mm-ipod taken before linking is checked instead.
#
# Callers set: verify (pcm4-verify), ident_prefix (unit root; empty on the
# unit, a fixture directory in host tests, which then use shasum), and
# ident_cache (a writable file for digests of this run). Output: one line per
# row, "match|MISMATCH|MISSING <kind> <path> [actual=<sha256>]". No file
# content and no identifiers are printed, only paths and digests.

ident_digest() {
    ident_known=$(awk -v p="$1" '$1 == p { print $2; exit }' "$ident_cache" 2>/dev/null) || ident_known=
    if [ -n "$ident_known" ]; then
        echo "$ident_known"
        return 0
    fi
    ident_known=$(ident_hash "$1") || return 1
    echo "$1 $ident_known" >> "$ident_cache"
    echo "$ident_known"
}

# ident_hash FILE: its sha256 (pcm4-verify on the unit, shasum in host tests).
ident_hash() {
    if [ -n "$ident_prefix" ]; then
        ident_sum=$(shasum -a 256 "$1" 2>/dev/null) || return 1
        ident_sum=${ident_sum%% *}
    else
        ident_sum=$("$verify" "$1" 2>/dev/null) || return 1
    fi
    [ "${#ident_sum}" -eq 64 ] || return 1
    echo "$ident_sum"
}

# ident_profile MANIFEST: prints every row's result; returns 0 when all hold.
ident_profile() {
    ident_ok=0
    ident_rows=0
    [ -f "$1" ] && [ -s "$1" ] || { echo "MISSING manifest $1"; return 1; }
    while read -r ident_kind ident_path ident_allowed ident_extra; do
        case "$ident_kind" in ''|'#'*) continue ;; esac
        if [ -n "$ident_extra" ] || [ -z "$ident_allowed" ]; then
            echo "MISMATCH manifest-row $ident_path"
            ident_ok=1
            continue
        fi
        case "$ident_path" in /*) ;; *) echo "MISMATCH manifest-row $ident_path"; ident_ok=1; continue ;; esac
        ident_rows=$((ident_rows + 1))
        ident_file=$ident_prefix$ident_path
        case "$ident_kind" in
            need|opt) ;;
            hmi)
                if [ -f "$ident_prefix/mnt/app/eso/hmi/lsd/development_activated" ] &&
                    [ -f "$ident_prefix/mnt/app/eso/hmi/lsd/lsd.jxe" ]; then
                    ident_file=$ident_prefix/mnt/app/eso/hmi/lsd/lsd.jxe
                fi
                ;;
            iap2)
                if [ -f "$ident_prefix/ramdisk/var/run/pcm4-iap2/iap2.stock.cfg" ]; then
                    ident_file=$ident_prefix/ramdisk/var/run/pcm4-iap2/iap2.stock.cfg
                fi
                ;;
            ipod)
                # r5 wired turn-by-turn: while the per-boot link makes PATH
                # read as our launcher, the RAM copy pcm4ac-iap2-align.sh took of
                # the stock mm-ipod before linking is checked instead.
                ident_stock=$ident_prefix/ramdisk/var/run/pcm4-iap2/mm-ipod.stock
                ident_launcher=$ident_prefix/mnt/app/root/pcm4-wireless/pcm4-mm-ipod
                # 0.7.5: own names; the callers keep their size record in ident_now.
                if [ -f "$ident_stock" ] && [ -f "$ident_launcher" ] && [ -f "$ident_file" ]; then
                    ident_pod_now=$(ident_digest "$ident_file") || ident_pod_now=
                    ident_pod_ours=$(ident_digest "$ident_launcher") || ident_pod_ours=
                    if [ -n "$ident_pod_now" ] && [ "$ident_pod_now" = "$ident_pod_ours" ]; then
                        ident_file=$ident_stock
                    fi
                fi
                ;;
            *) echo "MISMATCH manifest-kind $ident_kind $ident_path"; ident_ok=1; continue ;;
        esac
        if [ ! -e "$ident_file" ] && [ ! -L "$ident_file" ]; then
            if [ "$ident_kind" = opt ]; then
                echo "match opt $ident_path (absent)"
            else
                echo "MISSING $ident_kind $ident_path"
                ident_ok=1
            fi
            continue
        fi
        if [ ! -f "$ident_file" ]; then
            echo "MISMATCH $ident_kind $ident_path (not a regular file)"
            ident_ok=1
            continue
        fi
        if ! ident_actual=$(ident_digest "$ident_file"); then
            echo "MISMATCH $ident_kind $ident_path (unreadable)"
            ident_ok=1
            continue
        fi
        case ",$ident_allowed," in
            *",$ident_actual,"*) echo "match $ident_kind $ident_path" ;;
            *) echo "MISMATCH $ident_kind $ident_path actual=$ident_actual"; ident_ok=1 ;;
        esac
    done < "$1"
    [ "$ident_rows" -gt 0 ] || ident_ok=1
    return "$ident_ok"
}

# 0.6.13 fast boot check. ident_sizes MANIFEST prints the manifest itself, then
# the size of every file a row can resolve to (no hashing, no file content).
# boot.sh compares it with the copy it saved after the last full check that
# held, and hashes again only when anything differs: a firmware update, any
# changed size, or a new card (its manifest differs). Fails (no output to
# trust) when a size cannot be read; the caller then runs the full check.
ident_size() {
    if [ ! -e "$1" ] && [ ! -L "$1" ]; then
        echo "absent $1"
        return 0
    fi
    [ -f "$1" ] || return 1
    ident_bytes=$(ls -lL "$1" 2>/dev/null | awk 'NR == 1 && $5 ~ /^[0-9]+$/ { print $5 }') || return 1
    [ -n "$ident_bytes" ] || return 1
    echo "$ident_bytes $1"
}

# 0.7.5: the ipod row, as ident_profile reads it. While the r5 per-boot link
# makes PATH read as our launcher (Install on a live system), the size is the
# RAM stock copy's, printed under PATH: at boot (before the link) PATH is the
# stock file, so the record matches. Same launcher test as ident_profile,
# without hashing unless both sizes are equal. Linked with no stock copy:
# fails, nothing is recorded and the first boot checks every file.
ident_size_ipod() {
    ident_sz_line=$(ident_size "$1") || return 1
    ident_sz_stock=$ident_prefix/ramdisk/var/run/pcm4-iap2/mm-ipod.stock
    ident_sz_ours=$ident_prefix/mnt/app/root/pcm4-wireless/pcm4-mm-ipod
    if [ -f "$1" ] && [ -f "$ident_sz_ours" ]; then
        ident_sz_mine=$(ident_size "$ident_sz_ours") || return 1
        if [ "${ident_sz_line%% *}" = "${ident_sz_mine%% *}" ]; then
            ident_sz_a=$(ident_hash "$1") || return 1
            ident_sz_b=$(ident_hash "$ident_sz_ours") || return 1
            if [ "$ident_sz_a" = "$ident_sz_b" ]; then
                [ -f "$ident_sz_stock" ] || return 1
                ident_sz_line=$(ident_size "$ident_sz_stock") || return 1
                ident_sz_line="${ident_sz_line%% *} $1"
            fi
        fi
    fi
    echo "$ident_sz_line"
}

ident_sizes() {
    [ -f "$1" ] && [ -s "$1" ] || return 1
    cat "$1" || return 1
    while read -r ident_kind ident_path ident_allowed ident_extra; do
        case "$ident_kind" in ''|'#'*) continue ;; esac
        case "$ident_path" in /*) ;; *) return 1 ;; esac
        if [ "$ident_kind" = ipod ]; then
            ident_size_ipod "$ident_prefix$ident_path" || return 1
        else
            ident_size "$ident_prefix$ident_path" || return 1
        fi
    done < "$1"
    # The hmi row reads lsd.jxe instead while development_activated is set.
    ident_size "$ident_prefix/mnt/app/eso/hmi/lsd/development_activated" || return 1
    ident_size "$ident_prefix/mnt/app/eso/hmi/lsd/lsd.jxe" || return 1
}
