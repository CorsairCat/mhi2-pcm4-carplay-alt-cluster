from pathlib import Path
import hashlib, io, json, os, re, shutil, struct, subprocess, sys, tempfile, zipfile

P = Path(os.environ.get("CN1102_LAB", str(Path.home() / "cn1102-build")))
A = Path(__file__).resolve().parents[3]
D = Path(os.environ.get("EXPORT_DIR", str(P / "export")))
T = P / "private/arm"
R = P / ".tools/rgi"
Z = P / ".tools/llvm/ziglang/zig"
Q = P / ".tools/qnx65"
OUT = Path(os.environ.get("CN1102_OUT", str(P / "out")))
CARD_DIR = Path(__file__).resolve().parent

sys.path.insert(0, str(A / "wireless-us"))
sys.path.insert(0, str(A / "gpl-source/patchers"))
from card_zip import checked_card, write_card
from gem_gate import gate_wireless_release
import startup_order
import btstack_patcher_pcm4_mu1476 as bt
import si_wireless_patcher as si

BASE_ZIP = Path(os.environ.get("CN1102_BASE_ZIP", str(P / "private/releases/pcm4-wireless-carplay-v0.8.5-rc3-universal-sd.zip")))
BASE_SHA = "5b5ebd2d2d5579ea5bb018f4d5943684d41d50203c7cea821ff2ef93bc2cdfcc"
K = "pcm4ac-kit/"
W = "pcm4-wireless/"
V = K + "wired/"
FULL = V + "full/"
REC = W + "restore-kit/"
SELECT = "pcm4-select/"
PROF = SELECT + "profiles/"
CN = PROF + "cn1102/"
E = PROF + "mu1101/files/"
SELECTOR = SELECT + "select.sh"

def sha(b): return hashlib.sha256(b).hexdigest()
def digest(p): return sha(p.read_bytes())
def require(cond, detail="invariant failed"):
    if not cond:
        raise RuntimeError(f"CN1102 card build check failed: {detail}")
def load_hook_override():
    raw_path = os.environ.get("CN1102_HOOK_SO")
    if not raw_path:
        return None
    data = Path(raw_path).read_bytes()
    require(
        len(data) >= 52
        and data[:4] == b"\x7fELF"
        and data[4] == 1
        and data[5] == 1
        and data[6] == 1,
        f"CN1102_HOOK_SO is not a 32-bit LE ELF (v1): {raw_path}",
    )
    (
        e_type, e_machine, _e_ver, _e_entry, e_phoff, e_shoff,
        _e_flags, e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, _e_shstrndx,
    ) = struct.unpack_from("<HHIIIIIHHHHHH", data, 16)
    require(
        e_type == 3 and e_machine == 40 and e_ehsize == 52 and e_phentsize == 32 and e_phnum > 0,
        f"CN1102_HOOK_SO is not an ARM ET_DYN shared object: {raw_path}",
    )
    require(
        e_phoff >= 52 and e_phoff + e_phnum * e_phentsize <= len(data),
        f"CN1102_HOOK_SO program header table is truncated: {raw_path}",
    )
    has_load = False
    has_dyn = False
    for idx in range(e_phnum):
        p_type, p_offset, _p_va, _p_pa, p_filesz, _p_memsz, _p_flags, _p_align = struct.unpack_from(
            "<8I", data, e_phoff + idx * e_phentsize
        )
        require(p_offset + p_filesz <= len(data), f"CN1102_HOOK_SO segment {idx} is truncated: {raw_path}")
        if p_type == 1 and p_filesz > 0:
            has_load = True
        elif p_type == 2 and p_filesz > 0:
            has_dyn = True
    require(has_load and has_dyn, f"CN1102_HOOK_SO missing PT_LOAD or PT_DYNAMIC segment: {raw_path}")
    if e_shoff != 0:
        require(
            e_shentsize == 40 and e_shoff + e_shnum * e_shentsize <= len(data),
            f"CN1102_HOOK_SO section header table is truncated: {raw_path}",
        )
        for idx in range(e_shnum):
            _sh_name, sh_type, _sh_flags, _sh_addr, sh_off, sh_size = struct.unpack_from(
                "<6I", data, e_shoff + idx * e_shentsize
            )
            if sh_type != 8:
                require(sh_off + sh_size <= len(data), f"CN1102_HOOK_SO section {idx} is truncated: {raw_path}")
    for marker in (b"HIDDevicePostReport", b"HIDSingleTouchScreenFillReport", b"Eso_TouchScreen", b"cursor-pinch"):
        require(marker in data, f"CN1102_HOOK_SO missing expected hook marker {marker.decode()}: {raw_path}")
    expected_sha = os.environ.get("CN1102_HOOK_SHA256", "").strip().lower()
    if expected_sha:
        require(re.fullmatch("[0-9a-f]{64}", expected_sha), f"CN1102_HOOK_SHA256 is not a 64-hex SHA-256: {expected_sha}")
        actual_sha = sha(data)
        require(actual_sha == expected_sha, f"CN1102_HOOK_SO SHA-256 mismatch: got {actual_sha}, expected {expected_sha}")
    return data
def one(b, old, new):
    require(b.count(old) == 1, f"expected 1 match for {old[:60]!r}, got {b.count(old)}")
    return b.replace(old, new, 1)
def sums(files, names, base=""):
    return "".join(sha(files[base + n]) + "  " + n + "\n" for n in sorted(names)).encode()
def refresh(files, name, base):
    names = [line.split()[1] for line in files[name].decode().splitlines()]
    files[name] = sums(files, names, base)

def profiles(card):
    return sorted(
        n.rsplit("/", 1)[0] + "/"
        for n in card
        if n.startswith(PROF) and n.endswith("/overlay.sha256")
    )

def region_files(card, profile):
    prefix = profile + "files/"
    return {n[len(prefix):]: v for n, v in card.items() if n.startswith(prefix)}

def view(card, profile):
    common = {n: v for n, v in card.items() if n.startswith((W, K))}
    common.update(region_files(card, profile))
    return common

def index(card, profile):
    files = region_files(card, profile)
    card[profile + "overlay.sha256"] = "".join(
        f"{sha(data)} {name}\n" for name, data in sorted(files.items())
    ).encode()

def check_views(before, after, cn_view, recovery):
    expected_profiles = [CN] if recovery else sorted(profiles(before) + [CN])
    require(profiles(after) == expected_profiles, f"profile list mismatch: {profiles(after)}")
    for profile in profiles(after):
        actual = view(after, profile)
        expected = cn_view if profile == CN else view(before, profile)
        require(actual == expected, f"changed materialized payload for {profile}")
        require(actual[W + "identity.manifest"] == after[profile + "identity.manifest"], f"identity mismatch {profile}")
        rows = after[profile + "overlay.sha256"].decode().splitlines()
        files = region_files(after, profile)
        require(
            len(rows) == len(files) and set(rows) == {sha(data) + " " + n for n, data in files.items()},
            f"overlay rows mismatch for {profile}",
        )

def recovery_menu(card):
    # Deliberately manual, standard PCM4 GEM 4.14s CRLF ESD syntax (matching PR #44 assemble.py).
    for name in list(card):
        if name.startswith("esd/"):
            del card[name]
    lines = [
        "screen PCM4_CN main",
        "",
        "keyValue",
        "    value String sys 0x00000000 0",
        '    label "CN MU1102 manual recovery"',
        "    poll 0",
        "",
    ]
    for title, action in [
        ("Verify firmware", "check"),
        ("Installed version", "carplay-status"),
        ("Restore stock CarPlay files", "carplay-restore"),
    ]:
        name = "esd/scripts/pcm4-" + action + ".sh"
        cmd = action if action == "check" else "wireless " + action
        card[name] = (
            '#!/bin/sh\nexec /bin/sh "/net/mmx/fs/sda0/pcm4-select/select.sh" ' + cmd + "\n"
        ).encode()
        lines += [
            "script",
            f'    value sys 1 0x0100 "/net/mmx/fs/sda0/{name}"',
            f'    label "{title}"',
            "",
        ]
    card["esd/Launcher-sda0.esd"] = ("\r\n".join(lines) + "\r\n").encode()
def segments(data):
    start = struct.unpack_from("<I", data, 28)[0]
    stride, count = struct.unpack_from("<HH", data, 42)
    segs = []
    for i in range(count):
        typ, off, virt, phys, size, mem, flags, align = struct.unpack_from("<8I", data, start + i * stride)
        if typ == 1:
            require(off + size <= len(data), "ELF segment extends past end of file")
            segs.append((virt, flags, mem, align, data[off:off+size]))
    return segs

def build_cn_btstack(work):
    for name in ("build_universal_blob.py", "eir.c", "phone_sdp.h", "graft.c"):
        if name == "graft.c":
            data = (A / "gpl-source/hook/wireless/graft/graft.c").read_bytes()
            hdr = (Q / "sdp/target/qnx6/usr/include/sys/socket.h").read_bytes()
            require(b"MSG_NOSIGNAL\t0x0800" in hdr, "QNX sys/socket.h missing MSG_NOSIGNAL 0x0800")
            data = one(data, b"SEND(fd, data, count, 0x80); /* MSG_DONTWAIT */",
                       b"SEND(fd, data, count, 0x0880); /* MSG_DONTWAIT | MSG_NOSIGNAL */")
        else:
            data = subprocess.check_output(["git", "-C", str(R), "show", "HEAD:wireless/graft/" + name])
        if name.endswith(".py"):
            data = one(data, b"'-marm',", b"'-marm', '-mno-unaligned-access', '-mfpu=vfpv3-d16',")
            data = one(data, b"run('ld.lld', '-flavor', 'gnu',", b"run(" + repr(str(Z)).encode() + b", 'ld.lld',")
        (work / name).write_bytes(data)
    subprocess.run([sys.executable, "-B", str(work / "build_universal_blob.py")], cwd=work, stdout=subprocess.DEVNULL, check=True)
    out = work / "btstack"
    rc, res = bt.apply_graft(str(work / "out"), str(D / "btstack"), str(out))
    require(rc == 0 and res["status"] == "patched", (rc, res))
    data = out.read_bytes()
    require(bt.has_current_graft(data), "btstack missing current graft after patch")
    require(len(segments(data)) == len(segments((D / "btstack").read_bytes())) + 2, "btstack PT_LOAD segment delta != +2")
    return data

def build_cn_si(work):
    out = work / "smartphone_integrator"
    rc, res = si.apply_si_stage2(str(D / "smartphone_integrator"), str(out))
    require(rc == 0 and res["hooks"] == 6, (rc, res))
    return out.read_bytes()

def cn_startup_order():
    with zipfile.ZipFile(P / "private/stock.jar") as sz:
        hs_stock = sz.read("resources/hmi_startup.json")
    return startup_order.move(hs_stock)

def cn_lsd(r):
    # Preserve BOTH PR #44 startup.sh.in (persisted EARLY choice, pinned CN SHA/SIZE)
    # AND projection/nav-wait/bootcard hooks on top of CN exact stock lsd.sh!
    stock = (D / "lsd.sh").read_bytes()
    old = r[FULL + "lsd.sh"]
    order = one((A / "ports/jp1102/card/startup.sh.in").read_bytes().rstrip(), b"@SHA@", sha(cn_startup_order()).encode())
    order = one(order, b"@SIZE@", str((D / "lsd.jxe").stat().st_size).encode())
    stock = one(stock, b'VMOPTIONS="$VMOPTIONS -Dipl.config.dir.hmi_startup=$BASE_DIR/lsd"', order)
    boot = old[old.index(b"# PCM4 projection:"):old.index(b"# Java home:")]
    stock = one(stock, b"# Java home:", boot + b"# Java home:")
    nav = old[old.index(b"# PCM4 (0.7.18)"):old.index(b'VMOPTIONS="$VMOPTIONS -DWAIT_FOR_MAP_AVAILABLE=$PCM4_NAV_WAIT"')] + b'VMOPTIONS="$VMOPTIONS -DWAIT_FOR_MAP_AVAILABLE=$PCM4_NAV_WAIT"'
    stock = one(stock, b'VMOPTIONS="$VMOPTIONS -DWAIT_FOR_MAP_AVAILABLE=20000"', nav)
    return stock + b"\n" + old[old.index(b"# PCM4 (v0.6.7)"):]

def patch_runtime_v085(files, work):
    # Apply updated PR #44 runtime.patch cleanly onto v0.8.5-rc3:
    # - 6 scripts apply directly via git apply
    # - 4 scripts (pcm4ac-iap2-align, runtime, pcm4ac-start-ap, pcm4ac-wifi-ap) rebase cleanly
    #   onto v0.8.5-rc3 (which already carries wait=1, aggr, early, and slow retry backoff).
    patch_bytes = (A / "ports/jp1102/card/runtime.patch").read_bytes().replace(b"\n\n", b"\n \n")
    patch_bytes = one(patch_bytes, b"@JP_LIB_SHA256@", sha(files[W + "libpcm4-carplay.so"]).encode())

    clean_chunks = []
    for chunk in re.split(rb"(?=^--- a/)", patch_bytes, flags=re.M):
        if not chunk:
            continue
        first = chunk.splitlines()[0]
        if any(name in first for name in (b"pcm4ac-iap2-align.sh", b"runtime.sh", b"pcm4ac-start-ap.sh", b"pcm4ac-wifi-ap.sh")):
            continue
        clean_chunks.append(chunk)
    clean_patch = b"".join(clean_chunks)

    scripts = [
        "boot", "carplay-child", "pcm4ac-iap2-align", "runtime", "manage", "carplay",
        "pcm4ac-start-ap", "pcm4ac-wifi-ap", "pcm4ac-firewall", "saved-readback",
    ]
    (work / W).mkdir(parents=True, exist_ok=True)
    for s in scripts:
        (work / W / (s + ".sh")).write_bytes(files[W + s + ".sh"])
    subprocess.run(["git", "apply", "--whitespace=error", "-"], input=clean_patch, cwd=work, check=True)

    # 1. Rebase pcm4ac-iap2-align.sh onto v0.8.5-rc3
    iap_path = work / W / "pcm4ac-iap2-align.sh"
    iap = iap_path.read_text()
    iap_start = iap.index("resolve_name() {\n")
    iap_end = iap.index("\n}\n", iap_start) + 3
    iap = iap[:iap_start] + "resolve_name() {\n    [ ! -f \"$state/car-name.disabled\" ] || return 0\n    name_src=jp-default\n    echo PORSCHE\n}\n" + iap[iap_end:]
    iap = one(
        iap.encode(),
        b"apply_flag() {\n    v=$(sed -n",
        b"apply_flag() {\n    [ ! -L \"$state/$2\" ] || return 0\n    v=$(sed -n",
    ).decode()
    iap = one(
        iap.encode(),
        b'    a=0; [ ! -f "$state/wifi-video-aggr.enabled" ] || a=1\n    b=0; [ ! -f "$state/startup-before-navi.enabled" ] || b=1',
        b'    if [ -f "$state/wifi-video-aggr.disabled" ]; then a=0; else a=1; fi\n    if [ -f "$state/startup-before-navi.enabled" ] && [ ! -L "$state/startup-before-navi.enabled" ]; then b=1; else b=0; fi',
    ).decode()
    iap = one(
        iap.encode(),
        b"        apply_flag aggr wifi-video-aggr.enabled 1\n        apply_flag early startup-before-navi.enabled 1",
        b'        if [ -f "$ram/active" ] && [ ! -f "$root/jp-map-only" ]; then\n            apply_flag aggr wifi-video-aggr.disabled 0\n            apply_flag early startup-before-navi.enabled 1\n        fi',
    ).decode()
    iap = one(
        iap.encode(),
        b'    flag_state > "$flags_state.new" 2>/dev/null && mv -f "$flags_state.new" "$flags_state" 2>/dev/null\n    rgd_keep\n',
        b'    flag_state > "$flags_state.new" 2>/dev/null && mv -f "$flags_state.new" "$flags_state" 2>/dev/null\n',
    ).decode()
    iap = one(
        iap.encode(),
        b"    while :; do\n        keep_once",
        b'    while :; do\n        if [ -e "$state/resetting" ] || [ -e "$ram/jp-bt-failed" ] || [ ! -e "$ram/active" ]; then\n            rm -f "$flags_state" 2>/dev/null || :\n            return 0\n        fi\n        keep_once',
    ).decode()
    iap = one(
        iap.encode(),
        b'    keep) mkdir -p "$dir" 2>/dev/null; keeper; exit 0 ;;\n    start)\n        mkdir -p "$dir" 2>/dev/null && chmod 755 "$dir" 2>/dev/null\n        start_services\n        rgd_setup\n        [ -f "$state/keeper.disabled" ] || keeper </dev/null &\n        ;;',
        b'    jp-keep)\n        [ -f "$ram/active" ] && [ -d "$state" ] && [ ! -f "$state/resetting" ] &&\n            [ ! -f "$ram/jp-bt-failed" ] || exit 0\n        mkdir -p "$dir" && chmod 755 "$dir" || exit 1\n        eap_on=0\n        export EAP=0\n        [ -f "$state/keeper.disabled" ] || keeper\n        exit 0 ;;\n    start) exit 0 ;;  # USB identification, mm-ipod and guidance stay stock.\n    keep) mkdir -p "$dir" 2>/dev/null; keeper; exit 0 ;;',
    ).decode()
    iap_path.write_text(iap)

    # 2. Rebase pcm4ac-start-ap.sh (video bundling ON by default on 971 unless wifi-video-aggr.disabled exists)
    sap_path = work / W / "pcm4ac-start-ap.sh"
    sap = sap_path.read_text()
    sap = one(
        sap.encode(),
        b'aggr=${PCM4_WIFI_VIDEO_AGGR:-/mnt/persist/pcm4-wireless/wifi-video-aggr.enabled}',
        b'aggr=${PCM4_WIFI_VIDEO_AGGR:-/mnt/persist/pcm4-wireless/wifi-video-aggr.disabled}',
    ).decode()
    sap = one(
        sap.encode(),
        b'if [ -f "$aggr" ]; then',
        b'if [ ! -f "$aggr" ] && [ ! -L "$aggr" ]; then',
    ).decode()
    sap_path.write_text(sap)

    # 3. Rebase pcm4ac-wifi-ap.sh log line to match wifi-video-aggr.disabled default-on
    wap_path = work / W / "pcm4ac-wifi-ap.sh"
    wap = wap_path.read_text()
    wap = one(
        wap.encode(),
        b'if [ -f "$state/wifi-video-aggr.enabled" ]; then\n            say "start-ap.sh overlay active (video bundling setting on: video aggregation table at each hotspot start)"\n        else\n            say "start-ap.sh overlay active (video bundling setting off: stock table)"',
        b'if [ ! -f "$state/wifi-video-aggr.disabled" ]; then\n            say "start-ap.sh overlay active (video bundling default on: video aggregation table at each hotspot start)"\n        else\n            say "start-ap.sh overlay active (video bundling setting off: stock table)"',
    ).decode()
    wap_path.write_text(wap)

    # 4. Rebase runtime.sh cleanly onto v0.8.5-rc3 + embed PR #44 supervisor.sh.in
    rt_path = work / W / "runtime.sh"
    rt = rt_path.read_bytes()
    rt = one(rt, b'export H="$root"\n', b'export H="$root"\nexport CP_JP_REQUIRE_STA=1 CP_STA_MONITOR=1\n')
    rt = one(
        rt,
        b'running() { [ -f "$ram/active" ] && [ ! -f "$state/resetting" ]; }\nrunning || exit 0\n',
        b'running() { [ ! -f "$ram/jp-bt-failed" ] && [ -f "$ram/active" ] && [ ! -f "$state/resetting" ]; }\n',
    )
    rt = one(
        rt,
        b"    status=$?\n    trap - 0\n",
        b'    status=$?\n    trap - 0\n    if [ -f "$ram/jp-bt-failed" ] && [ -d "$state" ] && [ ! -e "$state/resetting" ]; then\n        : > "$state/jp-quarantine" || :\n        rm -f "$state/enabled" "$state/trial.pending" || :\n        echo "JP Bluetooth fault. Wireless stopped. Restart PCM for factory services."\n    fi\n',
    )
    rt = one(
        rt,
        b'    rm -f "$ram/runtime.pid"\n    exit "$status"\n}\ntrap finish 0\ntrap \x27exit 1\x27 1 2 15\n',
        b'    rm -f "$ram/runtime.pid" "$ram/jp-state" "$ram/jp-request"\n    exit "$status"\n}\ntrap finish 0\nrunning || exit 0\ntrap \x27exit 1\x27 1 2 15\nrm -f "$ram/jp-state" "$ram/jp-request"\n',
    )
    rt = one(
        rt,
        b'car_name=$(sh "$root/pcm4ac-iap2-align.sh" name 30 2>/dev/null) || car_name=',
        b'car_name=$(sh "$root/pcm4ac-iap2-align.sh" name 0 2>/dev/null) || car_name=',
    )
    rt = one(
        rt,
        b'echo "$label CarPlay car name set (${#car_name} bytes; PCM Bluetooth name, family suffix on the factory name, or its fallback; updated at each identification)."',
        b'echo "$label CarPlay car name set (${#car_name} bytes; JP default)."',
    )
    loop_start = rt.index(b"# 0.8.3: an unexpected end of the runtime")
    jp_block = (
        b"""# JP trial. Called only after the runtime's normal firewall check succeeds.
# Sampling does not wait for hashing or interfere with the daemon watchdog.
jp_last=
jp_count=0
jp_worker=
jp_attempts=0
jp_sample() {
    [ -f "$state/trial.consumed" ] && [ ! -e "$state/trial.pending" ] &&
        [ ! -e "$state/enabled" ] && [ ! -e "$state/resetting" ] &&
        [ ! -e "$ram/jp-bt-failed" ] && [ ! -e "$state/jp-quarantine" ] && [ -f "$ram/active" ] && [ -S "$prefix/tmp/carplay_si_control.sock" ] &&
        [ -f "$ram/session.media" ] && [ ! -L "$ram/session.media" ] || return 1
    IFS=' ' read -r jp_run jp_daemon jp_epoch jp_link jp_id jp_receiver jp_extra < "$ram/session.media" || return 1
    [ "$jp_run" = "$$" ] && [ -z "$jp_extra" ] || return 1
    for jp_value in "$jp_daemon" "$jp_epoch" "$jp_link" "$jp_id" "$jp_receiver"; do
        case "$jp_value" in ''|0*|*[!0-9]*) return 1 ;; esac
    done
    [ "$jp_daemon" != 1 ] && [ "$jp_receiver" != 1 ] &&
        kill -0 "$jp_daemon" 2>/dev/null && kill -0 "$jp_receiver" 2>/dev/null || return 1
    jp_now="$jp_run $jp_daemon $jp_epoch $jp_link $jp_id $jp_receiver"
}
jp_confirm() {
    [ -z "$jp_worker" ] || {
        if kill -0 "$jp_worker" 2>/dev/null; then return 0; fi
        wait "$jp_worker" 2>/dev/null || :
        jp_worker=
    }
    [ ! -f "$state/enabled" ] && [ "$jp_attempts" -lt 3 ] || return 0
    if ! jp_sample; then jp_last=; jp_count=0; return 0; fi
    if [ "$jp_last" != "$jp_now" ]; then jp_last=$jp_now; jp_count=1; return 0; fi
    jp_count=$((jp_count + 1))
    [ "$jp_count" -ge 3 ] && [ ! -e "${ram%/*}/.pcm4-wireless-install" ] || return 0
    jp_count=0
    jp_attempts=$((jp_attempts + 1))
    echo "JP: stable wireless media, verifying session (attempt $jp_attempts)."
    # Avoid competing with the cold media session while confirming the build.
    if command -v nice >/dev/null 2>&1; then
        nice -n 10 sh "$root/restore-kit/manage.sh" install "$root" "$jp_now" </dev/null &
    else
        sh "$root/restore-kit/manage.sh" install "$root" "$jp_now" </dev/null &
    fi
    jp_worker=$!
}

# Start once in the existing runtime environment. The JP supervisor
# below only retries a confirmed installation after checking ownership.
"$root/wireless_runtime" "$root/wireless-daemon" &
child=$!
"""
        + (A / "ports/jp1102/card/supervisor.sh.in").read_bytes().rstrip()
        + b"\n"
    )
    rt = rt[:loop_start] + jp_block
    rt_path.write_bytes(rt)

    # BUG 3 fix: enforce CN region check inside manage.sh (synced to restore-kit/manage.sh)
    mg_path = work / W / "manage.sh"
    mg = one(
        mg_path.read_bytes(),
        b"grep -q '^region=jp1102$' \"$jp_record\"",
        b"grep -q '^region=cn1102$' \"$jp_record\"",
    )
    require(b"region=jp1102" not in mg and b"grep -q '^region=cn1102$' \"$jp_record\"" in mg, "manage.sh region check mismatch")
    mg_path.write_bytes(mg)

    # v3 hardening: WC2 legacy jar hard-block inside carplay.sh install()
    cp_path = work / W / "carplay.sh"
    cp = one(
        cp_path.read_bytes(),
        b'install() {\n    [ "$(wireless_state)" = none ] && [ "$(wired_state)" = stock ] &&',
        b'install() {\n    for legacy in "$prefix/mnt/app/eso/hmi/lsd/jars/g24-wireless.jar" \\\n'
        b'        "$prefix/mnt/app/eso/hmi/lsd/jars/g24-wireless-menu.jar"; do\n'
        b'        [ ! -e "$legacy" ] && [ ! -L "$legacy" ] ||\n'
        b'            fail "Legacy WC2 jar found ($legacy). Uninstall WC2 back to stock and restart first."\n'
        b'    done\n'
        b'    [ "$(wireless_state)" = none ] && [ "$(wired_state)" = stock ] &&',
    )
    require(b"Legacy WC2 jar found" in cp, "carplay.sh missing legacy WC2 jar guard")
    cp_path.write_bytes(cp)

    for s in scripts:
        p = work / W / (s + ".sh")
        subprocess.run(["sh", "-n", str(p)], check=True)
        files[W + s + ".sh"] = p.read_bytes()
    return files

def merge_pf(r, files):
    for name in ("pf.conf", "pf.ppp0.conf", "pf.mlan0.conf", "pf.ecm0.conf"):
        base = W + "saved-pf/"
        src = base + "stock/" + name
        dst = base + "modified/" + name
        cn_pf = (D / name).read_bytes()
        anchor = (
            b'anchor "PCM4WirelessCarPlay" in on uap0 inet from (uap0:network) to any\n'
            b'load anchor "PCM4WirelessCarPlay" from "/etc/pcm4-carplay-pf.conf"\n'
        )
        require(one(r[E + dst], anchor, b"") == r[E + src] and b"PCM4WirelessCarPlay" not in cn_pf, f"unexpected pf template diff for {src}")
        fence = b"block in quick on $wlan_if from any to ($wlan_if)\n"
        require(re.search(rb'(?m)^wlan_if\s*=\s*"uap0"\s*$', cn_pf), f"missing uap0 wlan_if in {src}")
        files[src] = cn_pf
        files[dst] = one(cn_pf, fence, anchor + fence)
        require(files[dst].replace(anchor, b"") == cn_pf, f"modified pf anchor round-trip mismatch for {dst}")

def main():
    OUT.mkdir(parents=True, exist_ok=True)
    require(digest(BASE_ZIP) == BASE_SHA, "base v0.8.5-rc3 zip mismatch")
    r_raw = checked_card(BASE_ZIP)
    attrs = {k: a for k, (_, a) in r_raw.items()}
    r = {k: b for k, (b, _) in r_raw.items()}
    f = {k: v for k, v in r.items() if k.startswith((W, K))}
    f.update({k[len(E):]: v for k, v in r.items() if k.startswith(E)})

    # 1. Wired section: keep unmodified CN stock dio_manager (6595dfe6...) with LD_PRELOAD=libpcm4-carplay.so
    rows = [line.split("|") for line in r[E + FULL + "manifest"].decode().splitlines()]
    orig = {name: stock for name, _, _, _, stock in rows if stock != "NEW"}
    require(set(orig) == {"lsd.sh", "dio_manager"}, f"unexpected wired orig set: {sorted(orig)}")
    f[FULL + "dio_manager"] = (D / "dio_manager").read_bytes()
    f[FULL + "install.sh"] = one(
        f[FULL + "install.sh"],
        b'        directory=$(dirname "$prefix$target");mkdir -p "$directory"',
        b'''        if [ "$source" = dio_manager ] && [ "$expected" = "$original" ]; then
            "$verify" "$prefix$target" "$original" || fail 'OEM DIO changed during installation'
            continue
        fi
        directory=$(dirname "$prefix$target");mkdir -p "$directory"''',
    )
    f[FULL + "lsd.sh"] = cn_lsd(r)
    subprocess.run(["sh", "-n"], input=f[FULL + "lsd.sh"], check=True)
    f[FULL + "pcm4-cluster-addon.jar"] = (P / "private/hmi-lab.jar").read_bytes()
    for name in ("pcm4-projection-runtime", "libpcm4-carplay.so"):
        f[FULL + name] = (T / name).read_bytes()
    f[W + "libpcm4-carplay.so"] = f[FULL + "libpcm4-carplay.so"]
    f[V + "safe-area/custom.conf"] = b"PCM4SAFE1\n15 15 1170 570\nEND1\n"

    for n in (V + "complete.sh", K + "integration/install.sh", FULL + "install.sh"):
        src = f[n]
        for field in orig:
            src = src.replace(orig[field].encode(), digest(D / field).encode())
        f[n] = src
    f[V + "complete.sh"] = one(
        f[V + "complete.sh"],
        b'echo wired > "$app/complete-install"',
        b'if [ ! -f "$app/cluster-view" ]; then echo map-only > "$app/cluster-view"; fi\necho wired > "$app/complete-install"',
    )

    allow = {}
    for row in rows:
        name, path, perm, old, stock = row
        row[3] = sha(f[FULL + name])
        allow[path] = [row[3]]
        if stock != "NEW":
            row[4] = digest(D / name)
            if row[4] != row[3]:
                allow[path].append(row[4])
    f[FULL + "manifest"] = "".join("|".join(row) + "\n" for row in rows).encode()
    f[V + "known-variants.manifest"] = "".join(k + "|" + s + "\n" for k, vs in sorted(allow.items()) for s in vs).encode()
    refresh(f, FULL + "SHA256SUMS", FULL)

    # 2. CN v0.8.5-rc3 startup/hmi_startup.json & lsd.jxe.size
    f[W + "startup/hmi_startup.json"] = cn_startup_order()
    f[W + "startup/lsd.jxe.size"] = f"{(D / 'lsd.jxe').stat().st_size}\n".encode()

    # 3. Wireless binaries (CN btstack, CN SI, car-proven MU1101 wireless/dio_manager, v0.8.5-rc3 daemon)
    with tempfile.TemporaryDirectory(dir=P / "private") as tmp:
        bt_bin = build_cn_btstack(Path(tmp))
        si_bin = build_cn_si(Path(tmp))
        patch_runtime_v085(f, Path(tmp))
    daemon = (T / "wireless-daemon").read_bytes()
    require(all(x in daemon for x in (b"jp-request", b"jp-state", b"jp-priority", b"jp191-hold")), "wireless-daemon missing JP mailbox markers")
    f[W + "wireless-daemon"] = daemon
    f[W + "wireless/btstack"] = bt_bin
    f[W + "wireless/smartphone_integrator"] = si_bin
    # CRITICAL: use car-proven MU1101 wireless/dio_manager (17bde898...) which passes dio_symbols.h!
    # Wired /mnt/app/eso/bin/apps/dio_manager remains unmodified CN stock (6595dfe6...).
    f[W + "wireless/dio_manager"] = r[E + W + "wireless/dio_manager"]
    require(sha(f[W + "wireless/dio_manager"]) == "17bde8987c03df05f2151f29c8457ea2bc612e9213070170ea069d5466363cd5", "unexpected wireless dio_manager SHA-256")

    f[W + "region.conf"] = (
        r[E + W + "region.conf"]
        .replace(b"region=mu1101", b"region=cn1102")
        .replace(b"label=MU1101", b"label=CN")
        .replace(b"MHI2_CN_POG11_P1101", b"MHI2_CN_POG24_P1102")
        .replace(b"MU1101", b"MU1102")
    )
    f[W + "region.conf"] = one(f[W + "region.conf"], b"iap2_align=on", b"iap2_align=off")
    f[W + "pcm4ac-build"] = b"PCM4 CarPlay v0.8.5-rc3 CN POG24 MU1102 experimental local build\n"
    f[W + "factory.sha256"] = "".join(
        digest(D / Path(path).name) + "  " + path + "\n"
        for path in ("eso/bin/apps/btstack", "eso/bin/apps/smartphone_integrator", "eso/lib/libairplay.so", "eso/bin/apps/dio_manager")
    ).encode()
    merge_pf(r, f)

    # 4. Build strict CN MU1102 identity.manifest (stock load.orig, optional CN1102_EXTRA_LOAD_JAR).
    im = ["# CN POG24 P1102 MU1102 HW055 experimental profile. Accepts stock load.orig."]
    def row(kind, path, *hashes):
        require(all(re.fullmatch("[0-9a-f]{64}", h) for h in hashes), (path, hashes))
        im.append(" ".join([kind, path, ",".join(sorted(set(hashes)))]))
    row("need", "/mnt/app/eso/lib/libairplay.so", digest(D / "libairplay.so"))
    row("need", "/mnt/app/armle/lib/libnvss_video.so", digest(D / "libnvss_video.so"))
    row("need", "/mnt/app/root/lib-target/libnvmedia_audio.so", digest(D / "libnvmedia_audio.so"))
    row("need", "/eso/lib/libutil.so", digest(D / "libutil.so"))
    row("ipod", "/mnt/app/armle/usr/sbin/mm-ipod", digest(D / "mm-ipod"))
    row("need", "/mnt/app/armle/lib/dll/ipod-drvr-iap2.so", digest(D / "ipod-drvr-iap2.so"))
    row("need", "/mnt/app/armle/usr/lib/libiap2client.so.1", digest(D / "libiap2client.so.1"))
    row("hmi", "/ifs/lsd.jxe", digest(D / "lsd.jxe"))
    row("need", "/mnt/app/eso/bin/apps/btstack", digest(D / "btstack"), sha(f[W + "dispatch/btstack"]))
    row("need", "/mnt/app/eso/bin/apps/smartphone_integrator", digest(D / "smartphone_integrator"), sha(f[W + "dispatch/smartphone_integrator"]))
    row("opt", "/mnt/app/root/pcm4-wireless/wired/btstack", digest(D / "btstack"))
    row("opt", "/mnt/app/root/pcm4-wireless/wired/smartphone_integrator", digest(D / "smartphone_integrator"))
    for pf in ("pf.conf", "pf.ecm0.conf", "pf.mlan0.conf", "pf.ppp0.conf"):
        row("need", "/mnt/system/etc/" + pf, sha(f[W + "saved-pf/stock/" + pf]), sha(f[W + "saved-pf/modified/" + pf]))
    row("need", "/mnt/app/eso/bin/apps/dio_manager", *allow["/mnt/app/eso/bin/apps/dio_manager"])
    row("need", "/mnt/app/eso/hmi/lsd/lsd.sh", *allow["/mnt/app/eso/hmi/lsd/lsd.sh"])
    row("opt", "/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar", *allow["/mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar"])
    row("opt", "/mnt/app/root/pcm4-projection/control.sh", *allow["/mnt/app/root/pcm4-projection/control.sh"])
    row("opt", "/mnt/app/root/pcm4-projection/libpcm4-carplay.so", *allow["/mnt/app/root/pcm4-projection/libpcm4-carplay.so"])
    row("opt", "/mnt/app/root/pcm4-projection/pcm4-projection-runtime", *allow["/mnt/app/root/pcm4-projection/pcm4-projection-runtime"])
    row("opt", "/mnt/app/root/pcm4-projection/pcm4-verify", *allow["/mnt/app/root/pcm4-projection/pcm4-verify"])
    row("opt", "/mnt/app/root/pcm4-projection/supervisor.sh", *allow["/mnt/app/root/pcm4-projection/supervisor.sh"])
    extra_load = os.environ.get("CN1102_EXTRA_LOAD_JAR")
    load_hashes = [digest(D / "load.orig")] + ([digest(Path(extra_load))] if extra_load else [])
    row("need", "/mnt/app/eso/hmi/lsd/jars/load.jar", *load_hashes)
    row("need", "/mnt/app/eso/hmi/lsd/jars/diag.jar", digest(D / "diag.jar"))
    row("iap2", "/mnt/system/etc/mm/iap2.cfg", digest(D / "iap2.cfg"))
    row("need", "/mnt/app/armle/sbin/pfctl", digest(D / "pfctl"))
    row("need", "/mnt/app/armle/sbin/uaputl", digest(D / "uaputl"), sha(f[W + "uaputl/e0bf1966/uaputl"]))
    row("opt", "/mnt/app/root/pcm4-wireless/wired/uaputl", digest(D / "uaputl"))
    row("need", "/mnt/app/eso/telephone/start-ap.sh", digest(D / "start-ap.sh"), sha(f[W + "pcm4ac-start-ap.sh"]))
    f[W + "identity.manifest"] = ("\n".join(im) + "\n").encode()

    # Optional custom libcarplay_hook.so (e.g. built with PR #53 DIO_FILL_RETURN_ER fix).
    hook_override = load_hook_override()
    if hook_override is not None:
        require((W + "libcarplay_hook.so") in f, "base card missing libcarplay_hook.so")
        f[W + "libcarplay_hook.so"] = hook_override

    # 5. Refresh all manifests & restore-kit copies
    refresh(f, W + "saved-pf.sha256", W)
    for n in ("saved-pf.sha256", "factory.sha256", "carplay.sh", "manage.sh"):
        f[REC + n] = f[W + n]
    for p in list(f):
        if p.startswith(REC + K):
            rel = p[len(REC):]
            if rel in f:
                f[p] = f[rel]
    payload_entries = {
        line.split()[1] for line in f[W + "payload.sha256"].decode().splitlines() if line.strip()
    }
    if "factory.sha256" not in payload_entries:
        f[W + "payload.sha256"] += b"0  factory.sha256\n"
    refresh(f, W + "payload.sha256", W)
    final_entries = {
        line.split()[1] for line in f[W + "payload.sha256"].decode().splitlines() if line.strip()
    }
    require("factory.sha256" in final_entries and "restore-kit/factory.sha256" in final_entries, final_entries)

    # 6. Assemble BOTH cards following PR #44 assemble.py (zero common/overlay overlap!)
    original = profiles(r)
    require(len(original) == 9 and CN not in original, original)

    def build_archive(recovery=False):
        card = dict(r)
        # Do not ship boot-time automatic SD log marker on either CN card.
        card.pop("pcm4-log.txt", None)
        if recovery:
            for name in list(card):
                if name.startswith(PROF):
                    del card[name]
            recovery_menu(card)
        # Any shared file modified for CN MUST leave the common tree and move
        # into every profile's overlay so selecting CN cannot poison common checks.
        for name in list(r):
            if name.startswith((W, K)) and r[name] != f.get(name):
                del card[name]
                if not recovery:
                    for profile in original:
                        card.setdefault(profile + "files/" + name, r[name])
        for name, data in f.items():
            if name not in card:
                card[CN + "files/" + name] = data
        card[CN + "identity.manifest"] = f[W + "identity.manifest"]
        card[CN + "profile.conf"] = b"# Information only.\nlabel=CN1102 MHI2_CN_POG24_P1102 MU1102 (EXPERIMENTAL)\n"
        if recovery:
            card["README-CN1102-RECOVERY.txt"] = (
                b"CN MU1102 (MHI2_CN_POG24_P1102) manual recovery card.\n"
                b"No automatic restore marker. Run from GEM -> CN MU1102 manual recovery.\n"
            )
        else:
            card["README-CN1102-EXPERIMENTAL.txt"] = (
                b"CN MU1102 (MHI2_CN_POG24_P1102, HW055) experimental v0.8.5-rc3 local build.\n"
                b"v4 (PR #42/#43/#44/#48 + 360 screen recovery + supervisor + v2/v3 hardening). HOST/SANDBOX VERIFIED ONLY. Uninstall WC2 back to clean wired stock FIRST.\n"
                b"All 9 upstream POG11 profiles are byte-identical to v0.8.5-rc3.\n"
                b"wireless/dio_manager uses MU1101 (17bde898... car-proven); wired dio_manager is CN stock (6595dfe6...).\n"
                b"Accepts stock load.orig (23df7c7c...) at load.jar (plus CN1102_EXTRA_LOAD_JAR if set at build time).\n"
                b"Optional CN1102_HOOK_SO overrides pcm4-wireless/libcarplay_hook.so in the CN overlay only.\n"
            )
        for profile in ([] if recovery else original) + [CN]:
            index(card, profile)

        # Guard select.sh for cn1102 only (identical policy to PR #44)
        actions = ["check/check", "wireless/carplay-status", "wireless/status", "wireless/carplay-restore"]
        if not recovery:
            actions += ["wireless/backup", "wireless/carplay-install"]
        common = [n for n in card if n.startswith((K, W))]
        # Assert ZERO overlap between common tree and every profile overlay.
        common_set = set(common)
        for profile in ([] if recovery else original) + [CN]:
            overlap = common_set & set(region_files(card, profile))
            require(not overlap, f"common/overlay overlap in {profile}: {sorted(overlap)}")
        card[SELECT + "cn-common.sha256"] = sums(card, common)
        script = card[SELECTOR]
        g = b""
        for path in (CN + "identity.manifest", CN + "overlay.sha256", SELECT + "cn-common.sha256", SELECT + "identity-check.sh"):
            rel = path[len(SELECT):]
            g += f'[ "$(ident_hash "$here/{rel}")" = "{sha(card[path])}" ] || {{ echo "REFUSED: damaged {rel}"; exit 2; }}\n'.encode()
        script = one(script, b"matched=\n", g + b"matched=\n")
        policy = (
            'if [ "$matched" = cn1102 ]; then\n'
            '    case "$kind/$action" in\n'
            f'        {"|".join(actions)}) ;;\n'
            '        *) refuse_files "Action not supported on this CN card." ;;\n'
            '    esac\n'
            '    if [ "$action" = carplay-install ]; then\n'
            '        [ ! -e "$sd/pcm4-restore.txt" ] && [ ! -L "$sd/pcm4-restore.txt" ] ||\n'
            '            refuse_files "Remove the conflicting restore request."\n'
            '        for legacy in "$ident_prefix/mnt/app/eso/hmi/lsd/jars/g24-wireless.jar" \\\n'
            '            "$ident_prefix/mnt/app/eso/hmi/lsd/jars/g24-wireless-menu.jar"; do\n'
            '            [ ! -e "$legacy" ] && [ ! -L "$legacy" ] ||\n'
            '                refuse_files "Remove legacy WC2 jar ($legacy) before installing."\n'
            '        done\n'
            '    fi\n'
            '    while read -r digest rel extra; do\n'
            '        [ -z "$extra" ] && [ "${#digest}" -eq 64 ] || refuse_files "Invalid common file row."\n'
            '        case "$rel" in *..*|*[!a-zA-Z0-9_./-]*) refuse_files "Invalid common file path." ;; esac\n'
            '        case "$rel" in pcm4ac-kit/*|pcm4-wireless/*) ;; *) refuse_files "Unexpected file path." ;; esac\n'
            '        actual=$(ident_hash "$sd/$rel") || actual=\n'
            '        [ "$actual" = "$digest" ] || refuse_files "Common file damaged."\n'
            '    done < "$here/cn-common.sha256"\n'
            'fi\n'
        ).encode()
        script = one(
            script,
            b'        awk -v p="$rel" \'$2 == p { found = 1 } END { exit !found }\' "$overlay" && continue\n        rm -f "$sd/$rel"\n',
            b'        awk_rc=0\n        awk -v p="$rel" \'$2 == p { found = 1 } END { exit !found }\' "$overlay" || awk_rc=$?\n        [ "$awk_rc" -eq 0 ] && continue\n        [ "$awk_rc" -eq 1 ] || refuse_files "Overlay lookup failed (awk exit $awk_rc)."\n        rm -f "$sd/$rel"\n',
        )
        card[SELECTOR] = one(script, b"placed=0\n", policy + b"placed=0\n")
        subprocess.run(["sh", "-n"], input=card[SELECTOR], check=True)
        check_views(r, card, f, recovery)
        return card

    univ_card = build_archive(recovery=False)
    rec_card = build_archive(recovery=True)

    # Explicitly run upstream gem_gate against materialized universal view!
    univ_mat = view(univ_card, CN)
    for k, v in univ_card.items():
        if k.startswith("esd/") or k == SELECTOR:
            univ_mat[k] = v
    gate_wireless_release(univ_mat, "/net/mmx/fs/sda0")
    print("VERIFIED: upstream gem_gate passed on materialized CN universal view!")

    # Write BOTH ZIPs through write_card() so BOTH get root SHA256SUMS and pass checked_card()!
    univ_path = OUT / "cn1102-v0.8.5-rc3-experimental-universal-sd.zip"
    rec_path = OUT / "cn1102-v0.8.5-rc3-manual-restore-sd.zip"

    def _attr(k, b):
        if k in attrs:
            return attrs[k]
        rel = k.split("/files/", 1)[-1]
        if rel in attrs:
            return attrs[rel]
        if PROF + "mu1101/files/" + rel in attrs:
            return attrs[PROF + "mu1101/files/" + rel]
        exec_bit = k.endswith(".sh") or b.startswith(b"\x7fELF") or b.startswith(b"#!/bin/sh")
        return (0o100755 if exec_bit else 0o100644) << 16

    staged = []
    created_tmp = []
    try:
        for label, zp, card, recovery in [
            ("UNIVERSAL", univ_path, univ_card, False),
            ("RECOVERY", rec_path, rec_card, True),
        ]:
            tmp_zp = OUT / (zp.name + ".tmp")
            tmp_sha = OUT / (zp.name + ".sha256.tmp")
            created_tmp.extend((tmp_zp, tmp_sha))
            write_card({k: (v, _attr(k, v)) for k, v in card.items()}, tmp_zp)
            # Re-read and verify via checked_card() (validates root SHA256SUMS)
            reread = {k: v[0] for k, v in checked_card(tmp_zp).items()}
            check_views(r, reread, f, recovery)
            require(not {"pcm4-log.txt", "pcm4-restore.txt"}.intersection(reread), (label, "boot marker present"))
            sh_cnt = 0
            for name, data in sorted(reread.items()):
                if name.endswith(".sh"):
                    subprocess.run(["sh", "-n"], input=data, check=True)
                    sh_cnt += 1
            ov_rows = reread[CN + "overlay.sha256"].decode().splitlines()
            common_set = {l.split()[1] for l in reread[SELECT + "cn-common.sha256"].decode().splitlines()}
            ov_set = {l.split()[1] for l in ov_rows}
            require(not (common_set & ov_set), (label, "overlap", common_set & ov_set))
            mat = view(reread, CN)
            # Verify factory.sha256 exact entry + region=cn1102 in BOTH manage.sh copies
            p_entries = {l.split()[1] for l in mat[W + "payload.sha256"].decode().splitlines()}
            require("factory.sha256" in p_entries and "restore-kit/factory.sha256" in p_entries, label)
            for mpath in (W + "manage.sh", REC + "manage.sh"):
                mtxt = mat[mpath].decode()
                require("region=jp1102" not in mtxt and "grep -q '^region=cn1102$' \"$jp_record\"" in mtxt, (label, mpath))
            for line in mat[W + "payload.sha256"].decode().splitlines():
                h, rel = line.split()
                require(sha(mat[W + rel]) == h, (label, "payload", rel))
            for line in mat[W + "saved-pf.sha256"].decode().splitlines():
                h, rel = line.split()
                require(sha(mat[W + rel]) == h, (label, "saved-pf", rel))
            for line in mat[FULL + "SHA256SUMS"].decode().splitlines():
                h, rel = line.split()
                require(sha(mat[FULL + rel]) == h, (label, "wired", rel))
            if hook_override is not None:
                require(sha(mat[W + "libcarplay_hook.so"]) == sha(hook_override), (label, "hook override mismatch"))
            # Confirm NO g24cp.jar and stock load.orig hash present
            im_txt = reread[CN + "identity.manifest"].decode()
            require("g24cp.jar" not in im_txt, (label, "g24cp.jar must not appear in identity.manifest"))
            require("23df7c7c4d9f7996358b82d1852bf059dff03ee30e3828be64525f3970dcf785" in im_txt, (label, "missing stock load.orig hash"))
            require("17bde8987c03df05f2151f29c8457ea2bc612e9213070170ea069d5466363cd5" in mat[W + "payload.sha256"].decode(), (label, "missing wireless dio_manager hash in payload.sha256"))
            require("6595dfe602b68e2aaf0b268562575f0484e605037576b9998aa197fc9560b33a" in im_txt, (label, "missing stock CN dio_manager hash in identity.manifest"))
            require((W + "startup/hmi_startup.json") in mat and (W + "startup/lsd.jxe.size") in mat, (label, "missing startup order files"))
            require(b"startup-before-navi.enabled" in mat[FULL + "lsd.sh"] and b"jp181_applied" in mat[FULL + "lsd.sh"], (label, "lsd.sh missing startup/jp181 markers"))
            require(b"jp17_policy" in mat[W + "runtime.sh"] and b"jp19_safe" in mat[W + "runtime.sh"], (label, "runtime.sh missing jp17/jp19 markers"))
            require(b"jp971-public-v2" in mat[W + "boot.sh"] and b"jp971-public-v2" in mat[W + "carplay-child.sh"], (label, "boot/child missing jp971-public-v2 marker"))
            require(b"jp971-public-v2" in mat[W + "manage.sh"] and b"jp971-public-v2" in mat[FULL + "lsd.sh"], (label, "manage/lsd missing jp971-public-v2 marker"))
            if recovery:
                esd = reread["esd/Launcher-sda0.esd"]
                require(b"\r\n" in esd and b"\n" not in esd.replace(b"\r\n", b""), "recovery esd must use CRLF line endings")
                require(b'value sys 1 0x0100 "/net/mmx/fs/sda0/esd/scripts/pcm4-check.sh"' in esd, "recovery esd missing pcm4-check.sh entry")
                require(b'select.sh" check' in reread["esd/scripts/pcm4-check.sh"], "pcm4-check.sh missing select.sh check")
            zsha = digest(tmp_zp)
            with open(tmp_sha, "w", encoding="utf-8", newline="\n") as sf:
                sf.write(f"{zsha}  {zp.name}\n")
            summary = (
                f"VERIFIED {label}: {zp.name} size={tmp_zp.stat().st_size} sha256={zsha} "
                f"entries={len(reread)} sh_checked={sh_cnt} common={len(common_set)} "
                f"overlay={len(ov_rows)} overlap=0"
            )
            staged.append((tmp_zp, zp, tmp_sha, OUT / (zp.name + ".sha256"), summary))
    except BaseException:
        for p in created_tmp:
            if p.exists():
                p.unlink()
        raise
    # Publish only after both archives and sidecars pass verification.
    for tmp_zp, zp, tmp_sha, sha_path, summary in staged:
        os.replace(tmp_zp, zp)
        os.replace(tmp_sha, sha_path)
        print(summary)

if __name__ == "__main__":
    main()
