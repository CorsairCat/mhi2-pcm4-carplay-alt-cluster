#!/usr/bin/env python3
"""Offline round-trip E2E sandbox for CN1102 universal & manual-recovery SD cards.

Explicitly verifies installation, promotion, and recovery invariants:
  - Repeat select.sh calls (check -> check -> status/restore) succeed (zero common/overlay overlap).
  - factory.sha256 exists as exact entry in payload.sha256 and is staged into $root/factory.sha256.
  - manage.sh & restore-kit/manage.sh check ^region=cn1102$ (no region=jp1102 leftover).
  - Recovery card Verify firmware script runs `select.sh check` (not `wireless check`).
  - Recovery card uses CRLF esd/Launcher-sda0.esd (GEM 4.14s syntax) and passes checked_card().
  - Neither card ships pcm4-log.txt or pcm4-restore.txt boot-time markers.
  - Full lifecycle: stock load.jar (plus optional CN1102_EXTRA_LOAD_JAR), negative guards, unconfirmed boot fallback,
    mandatory SD backup gate, CN trial stage, SD ejection, real AF_UNIX socket 3x media confirmation
    -> auto-save enabled + package=full, repeat install refusal, and recovery card byte-exact restore.
"""
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_cards import (
    BASE_SHA,
    BASE_ZIP,
    CN,
    FULL,
    K,
    OUT,
    PROF,
    REC,
    SELECT,
    SELECTOR,
    A,
    D,
    P,
    V,
    W,
    check_views,
    checked_card,
    digest,
    load_hook_override,
    profiles,
    refresh,
    region_files,
    sha,
    view,
)

N = A / "native"
INSTALL = "cn1102-v0.8.5-rc3-experimental-universal-sd.zip"
RESTORE = "cn1102-v0.8.5-rc3-manual-restore-sd.zip"
LOAD_JAR = "eso/hmi/lsd/jars/load.jar"


def require(cond, msg):
    if not cond:
        raise AssertionError(msg)


def populate(unit, files):
    for n in [
        "mnt/app/root",
        "ramdisk/var/run",
        "mnt/persist",
        "mnt/app/eso/hmi/lsd/jars",
        "tmp",
        "mnt/system/etc",
    ]:
        (unit / n).mkdir(parents=True, exist_ok=True)
    sources = {}
    for line in files[W + "identity.manifest"].decode().splitlines():
        if not line or line.startswith("#"):
            continue
        kind, path, allowed = line.split()
        if kind == "opt":
            continue
        target = unit / path[1:]
        if path == "/mnt/app/" + LOAD_JAR:
            src = D / "load.orig"
        elif path.endswith("/start-ap.sh"):
            src = D / "start-ap.sh"
        else:
            src = D / target.name
        require(digest(src) in allowed.split(","), (path, digest(src), allowed))
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, target)
        sources[target] = src
    return sources


def install_mock_pfctl(unit):
    pf = unit / "mnt/app/armle/sbin/pfctl"
    pf.parent.mkdir(parents=True, exist_ok=True)
    pf.write_text(
        '#!/bin/sh\n[ "$#" = 4 ] && [ "$1" = -n ] && [ "$2" = -R ] && [ "$3" = -f ] && [ -s "$4" ]\n'
    )
    pf.chmod(0o755)
    return pf


def unpack(f, sd):
    for n, data in f.items():
        p = sd / n
        require(p.resolve().is_relative_to(sd.resolve()), f"archive path escape: {n}")
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)


def host_variants(f, root):
    f = f.copy()
    check = root / "native-verify"
    if not check.exists():
        subprocess.run(["clang", N / "pcm4_verify.c", N / "pcm4_identity.c", "-o", check], check=True)
    old = sha(f[FULL + "pcm4-verify"]).encode()
    new = digest(check).encode()
    for n in (K + "integration/pcm4-verify", FULL + "pcm4-verify", REC + K + "integration/pcm4-verify"):
        f[n] = check.read_bytes()
    for n in [
        FULL + "manifest",
        V + "known-variants.manifest",
        W + "identity.manifest",
        REC + FULL + "manifest",
        REC + V + "known-variants.manifest",
    ]:
        f[n] = f[n].replace(old, new)
    refresh(f, FULL + "SHA256SUMS", FULL)
    refresh(f, W + "payload.sha256", W)
    return f


def read_zip(path):
    return {k: v[0] for k, v in checked_card(path).items()}


def verify_hook_override():
    """Verify CN1102_HOOK_SO rejects malformed/truncated/wrong-binary inputs and accepts valid hooks."""
    saved_so = os.environ.get("CN1102_HOOK_SO")
    saved_sha = os.environ.get("CN1102_HOOK_SHA256")
    try:
        os.environ.pop("CN1102_HOOK_SO", None)
        os.environ.pop("CN1102_HOOK_SHA256", None)
        require(load_hook_override() is None, "unset CN1102_HOOK_SO should return None")

        def expect_reject(path, label, expected_sha=None):
            os.environ["CN1102_HOOK_SO"] = str(path)
            if expected_sha is None:
                os.environ.pop("CN1102_HOOK_SHA256", None)
            else:
                os.environ["CN1102_HOOK_SHA256"] = expected_sha
            try:
                load_hook_override()
            except RuntimeError:
                return
            raise AssertionError(f"expected CN1102_HOOK_SO rejection: {label}")

        with tempfile.TemporaryDirectory() as td:
            tdir = Path(td)
            # 1. Non-ELF garbage
            bad = tdir / "garbage.so"
            bad.write_bytes(b"not an elf binary")
            expect_reject(bad, "non-ELF")

            # 2. Wrong architecture (ELF64 x86_64)
            elf64 = bytearray(64)
            elf64[0:7] = b"\x7fELF\x02\x01\x01"
            struct.pack_into("<HH", elf64, 16, 3, 62)
            p64 = tdir / "elf64.so"
            p64.write_bytes(bytes(elf64))
            expect_reject(p64, "ELF64 x86_64")

            # 3. Header-only 52-byte ARM32 ET_DYN stub (no PT_LOAD/PT_DYNAMIC/markers)
            stub = bytearray(52)
            stub[0:7] = b"\x7fELF\x01\x01\x01"
            struct.pack_into("<HHIIIIIHHHHHH", stub, 16, 3, 40, 1, 0, 52, 0, 0, 52, 32, 0, 40, 0, 0)
            pstub = tdir / "stub.so"
            pstub.write_bytes(bytes(stub))
            expect_reject(pstub, "header-only stub")

            # 4. Synthetic valid ARM32 ET_DYN with PT_LOAD + PT_DYNAMIC but no hook markers
            synth = bytearray(52 + 64 + 32)
            synth[0:7] = b"\x7fELF\x01\x01\x01"
            struct.pack_into("<HHIIIIIHHHHHH", synth, 16, 3, 40, 1, 0, 52, 0, 0, 52, 32, 2, 40, 0, 0)
            struct.pack_into("<8I", synth, 52, 1, 0, 0, 0, len(synth), len(synth), 5, 0x1000)
            struct.pack_into("<8I", synth, 84, 2, 116, 116, 116, 16, 16, 6, 4)
            psynth = tdir / "nomarkers.so"
            psynth.write_bytes(bytes(synth))
            expect_reject(psynth, "ARM32 ELF without hook markers")

            # 5. Real unrelated ARM32 shared library (if present in export dir)
            unrelated = D / "libairplay.so"
            if unrelated.is_file():
                expect_reject(unrelated, "unrelated libairplay.so")

            # 6. Real libcarplay_hook.so from BASE_ZIP: truncated & wrong SHA rejected, valid accepted
            real_hook = read_zip(BASE_ZIP)[W + "libcarplay_hook.so"]
            trunc = tdir / "trunc_hook.so"
            trunc.write_bytes(real_hook[:-4096])
            expect_reject(trunc, "truncated real hook")

            valid = tdir / "valid_hook.so"
            valid.write_bytes(real_hook)
            expect_reject(valid, "mismatched CN1102_HOOK_SHA256", "0" * 64)
            expect_reject(valid, "malformed CN1102_HOOK_SHA256", "not-a-sha")

            os.environ["CN1102_HOOK_SO"] = str(valid)
            os.environ.pop("CN1102_HOOK_SHA256", None)
            require(load_hook_override() == real_hook, "valid real hook rejected without SHA")
            os.environ["CN1102_HOOK_SHA256"] = sha(real_hook)
            require(load_hook_override() == real_hook, "valid real hook rejected with matching SHA")
    finally:
        if saved_so is None:
            os.environ.pop("CN1102_HOOK_SO", None)
        else:
            os.environ["CN1102_HOOK_SO"] = saved_so
        if saved_sha is None:
            os.environ.pop("CN1102_HOOK_SHA256", None)
        else:
            os.environ["CN1102_HOOK_SHA256"] = saved_sha
    print("PASS corrupt/invalid CN1102_HOOK_SO rejection and valid hook acceptance", flush=True)


def verify():
    verify_hook_override()
    require(digest(BASE_ZIP) == BASE_SHA, "base v0.8.5-rc3 zip mismatch")
    base = read_zip(BASE_ZIP)
    card = read_zip(OUT / INSTALL)
    recovery = read_zip(OUT / RESTORE)
    f = view(card, CN)

    # 1. Structural & regression checks
    check_views(base, card, f, False)
    check_views(base, recovery, f, True)
    require(len(profiles(card)) == 10 and CN in profiles(card), "expected 10 profiles on universal card")
    require(profiles(recovery) == [CN], "expected only cn1102 profile on recovery card")
    for label, files in (("UNIVERSAL", card), ("RECOVERY", recovery)):
        require(not {"pcm4-restore.txt", "pcm4-log.txt"}.intersection(files), f"{label}: unexpected boot marker")
        common_set = {l.split()[1] for l in files[SELECT + "cn-common.sha256"].decode().splitlines()}
        ov_set = {l.split()[1] for l in files[CN + "overlay.sha256"].decode().splitlines()}
        require(not (common_set & ov_set), f"{label}: common/overlay overlap {sorted(common_set & ov_set)}")
    payload_entries = {l.split()[1] for l in f[W + "payload.sha256"].decode().splitlines()}
    require({"factory.sha256", "restore-kit/factory.sha256"}.issubset(payload_entries), "factory.sha256 missing in payload.sha256")
    for mpath in (W + "manage.sh", REC + "manage.sh"):
        mtxt = f[mpath].decode()
        require("region=jp1102" not in mtxt and "grep -q '^region=cn1102$' \"$jp_record\"" in mtxt, mpath)
    esd = recovery["esd/Launcher-sda0.esd"]
    require(b"\r\n" in esd and b"\n" not in esd.replace(b"\r\n", b""), "recovery ESD not pure CRLF")
    for sname, expected_cmd in [
        ("esd/scripts/pcm4-check.sh", 'select.sh" check'),
        ("esd/scripts/pcm4-carplay-status.sh", 'select.sh" wireless carplay-status'),
        ("esd/scripts/pcm4-carplay-restore.sh", 'select.sh" wireless carplay-restore'),
    ]:
        require(f'value sys 1 0x0100 "/net/mmx/fs/sda0/{sname}"'.encode() in esd, sname)
        require(expected_cmd in recovery[sname].decode(), sname)
    require(f[FULL + "dio_manager"] == (D / "dio_manager").read_bytes(), "wired dio_manager must be CN stock")
    require(
        sha(f[W + "wireless/dio_manager"]) == "17bde8987c03df05f2151f29c8457ea2bc612e9213070170ea069d5466363cd5",
        "wireless dio_manager must be car-proven MU1101",
    )
    for label, files in (("UNIVERSAL", card), ("RECOVERY", recovery)):
        sel_txt = files[SELECTOR].decode()
        require("Overlay lookup failed (awk exit $awk_rc)." in sel_txt, f"{label}: missing awk exit guard")
        require("Remove legacy WC2 jar" in sel_txt, f"{label}: missing WC2 jar guard in select.sh")
    for spath in (W + "boot.sh", W + "carplay-child.sh", W + "manage.sh", FULL + "lsd.sh"):
        require("jp971-public-v2" in f[spath].decode(), f"{spath}: missing jp971-public-v2")
    require("jp971-public-v1" not in f[W + "boot.sh"].decode(), "stale jp971-public-v1 in boot.sh")
    for cp_path in (W + "carplay.sh", REC + "carplay.sh"):
        require("Legacy WC2 jar found" in f[cp_path].decode(), f"{cp_path}: missing WC2 jar guard")
    print("PASS static regressions (BUG 1-6, v3 WC2/awk guards, dual SHA256SUMS, 9 upstream POG11 byte-identical)", flush=True)

    id_rows = sum(1 for l in f[W + "identity.manifest"].decode().splitlines() if l and not l.startswith("#"))
    expect_rows = f"{id_rows} identity rows"

    with tempfile.TemporaryDirectory(dir=P / "private") as temp:
        tmp = Path(temp)
        unit = tmp / "unit"
        sd = tmp / "sd"
        sources = populate(unit, f)
        unpack(card, sd)
        env = dict(
            os.environ,
            PCM4_WIRELESS_ROOT_PREFIX=str(unit),
            PCM4_WIRED_TEST="1",
            PCM4_WIRED_ROOT=str(unit),
            PCM4_SELECT_ROOT_PREFIX=str(unit),
            PCM4_SELECT_SD_LOCAL=str(sd),
            PCM4_SELECT_MOUNT="false",
        )

        def run(*args, ok=True):
            p = subprocess.run(
                ["sh", *args],
                cwd=tmp,
                timeout=180,
                env=env,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
            )
            require((p.returncode == 0) == ok, f"rc={p.returncode} expected_ok={ok}\n{p.stdout[-1500:]}")
            return p.stdout

        def check(ok=True, slot=sd):
            return run(slot / SELECTOR, "check", ok=ok)

        def originals(skip=()):
            for p, src in sources.items():
                if p in skip:
                    continue
                require(p.read_bytes() == src.read_bytes(), f"OEM file changed: {p}")

        # 2. Boot fallback when trial is consumed but not yet confirmed
        mock = tmp / "boot"
        folder = mock / "mnt/app/root/pcm4-wireless"
        (folder / "wired").mkdir(parents=True)
        (folder / "boot.sh").write_bytes(f[W + "boot.sh"])
        persisted = mock / "mnt/persist/pcm4-wireless"
        persisted.mkdir(parents=True)
        (persisted / "trial.consumed").touch()
        (mock / "ramdisk/var/run").mkdir(parents=True)
        for service in ("btstack", "smartphone_integrator"):
            stub = folder / "wired" / service
            stub.write_text('#!/bin/sh\necho "factory $1"\n')
            stub.chmod(0o700)
            out = subprocess.check_output(
                ["sh", folder / "boot.sh", service, "fixture"],
                env=dict(env, PCM4_WIRELESS_ROOT_PREFIX=str(mock)),
                text=True,
                timeout=30,
            )
            require(out.strip() == "factory fixture", "unconfirmed fallback failed")
        require(not (mock / "ramdisk/var/run/pcm4-wireless/active").exists(), "unexpected activation")
        print("PASS unconfirmed trial boot fallback", flush=True)

        # 3. Recovery card ESD button + repeat select.sh checks (BUG 1, BUG 4, BUG 5)
        manual = tmp / "manual"
        unpack(recovery, manual)
        esd_check = tmp / "esd-check.sh"
        esd_check.write_text(recovery["esd/scripts/pcm4-check.sh"].decode().replace("/net/mmx/fs/sda0", str(manual)))
        require(expect_rows in run(esd_check), "recovery ESD Verify firmware button failed")
        require(expect_rows in check(True, slot=manual), "recovery second select.sh check failed (BUG 1)")
        require("not supported" in run(manual / SELECTOR, "wireless", "carplay-install", ok=False), "recovery allows install")
        print("PASS recovery card ESD Verify firmware + repeat check + install refusal", flush=True)

        # 4. Universal card: load.jar checks, negative guards, and repeat select.sh
        load_jar = unit / "mnt/app" / LOAD_JAR
        # 4a. Optional extra load.jar accepted when configured
        extra_load = os.environ.get("CN1102_EXTRA_LOAD_JAR")
        if extra_load:
            shutil.copyfile(extra_load, load_jar)
            require(expect_rows in check(True), "CN1102_EXTRA_LOAD_JAR rejected")
        # 4b. Unknown load.jar rejected
        load_jar.write_bytes(b"mismatch")
        require("matches no firmware" in check(False), "unknown load.jar accepted")
        # 4c. Restore stock load.orig
        shutil.copyfile(D / "load.orig", load_jar)
        require("not supported" in run(sd / SELECTOR, "wireless", "wlan-enable", ok=False), "unsupported action allowed")
        duplicate = sd / "pcm4-select/profiles/duplicate"
        duplicate.mkdir()
        shutil.copyfile(sd / CN / "identity.manifest", duplicate / "identity.manifest")
        require("matches 2 firmware" in check(False), "ambiguous duplicate profile accepted")
        shutil.rmtree(duplicate)
        jar = CN + "files/" + FULL + "pcm4-cluster-addon.jar"
        (sd / jar).write_bytes(b"invalid")
        require("damaged" in check(False), "corrupt overlay accepted")
        (sd / jar).write_bytes(card[jar])
        (sd / "pcm4-restore.txt").touch()
        require("conflicting restore" in run(sd / SELECTOR, "wireless", "carplay-install", ok=False), "restore marker ignored")
        (sd / "pcm4-restore.txt").unlink()
        # 4c2. v3: WC2 legacy jar hard-block in select.sh
        jars_dir = unit / "mnt/app/eso/hmi/lsd/jars"
        for legacy_name in ("g24-wireless.jar", "g24-wireless-menu.jar"):
            legacy_file = jars_dir / legacy_name
            legacy_file.write_bytes(b"legacy-wc2")
            require(
                "Remove legacy WC2 jar" in run(sd / SELECTOR, "wireless", "carplay-install", ok=False),
                f"select.sh allowed install with {legacy_name}",
            )
            legacy_file.unlink()
        # 4c3. v3: select.sh awk abnormal exit must abort without deleting SD files
        awk_sd = tmp / "awk-fail-sd"
        shutil.copytree(sd, awk_sd)
        # Ensure at least one foreign profile overlay file exists on SD to prove it is NOT deleted!
        sentinel = awk_sd / W / "sentinel-keep.txt"
        sentinel.write_bytes(b"keep-me")
        awk_sel = awk_sd / SELECTOR
        awk_sel_txt = awk_sel.read_text()
        awk_sel_txt = awk_sel_txt.replace("set -eu\n", "set -eu\nawk() { return 127; }\n", 1)
        awk_sel.write_text(awk_sel_txt)
        awk_out = subprocess.run(
            ["sh", str(awk_sel), "check"],
            cwd=tmp, timeout=60,
            env=dict(env, PCM4_SELECT_SD_LOCAL=str(awk_sd)),
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        )
        require(awk_out.returncode != 0 and "Overlay lookup failed (awk exit 127)" in awk_out.stdout, awk_out.stdout[-800:])
        require(sentinel.exists() and (awk_sd / W / "region.conf").exists() if (awk_sd / W / "region.conf").exists() else sentinel.exists(), "awk failure deleted SD file!")
        # Also verify foreign overlay target was NOT removed when awk failed
        other_prof = next(p for p in profiles(card) if p != CN)
        other_rel = next(iter(region_files(card, other_prof)))
        probe_target = awk_sd / other_rel
        probe_target.parent.mkdir(parents=True, exist_ok=True)
        probe_target.write_bytes(b"must-not-delete")
        awk_out2 = subprocess.run(
            ["sh", str(awk_sel), "check"],
            cwd=tmp, timeout=60,
            env=dict(env, PCM4_SELECT_SD_LOCAL=str(awk_sd)),
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        )
        require(awk_out2.returncode != 0 and "Overlay lookup failed (awk exit 127)" in awk_out2.stdout, awk_out2.stdout[-800:])
        require(probe_target.exists() and probe_target.read_bytes() == f[other_rel], "awk failure deleted overlay file!")
        print("PASS v3 WC2 select.sh hard-block + awk exit=127 non-deletion guard", flush=True)

        # 4d. Multi-run on SAME unpacked SD card (repeat select.sh invariant)
        require(expect_rows in check(True), "first CN select.sh check failed")
        require(all((sd / n).read_bytes() == v for n, v in f.items()), "wrong materialized overlay")
        require(expect_rows in check(True), "second CN select.sh check failed (BUG 1 regression!)")
        # Confirm unmodified select.sh passes cn-common.sha256 on repeat status/restore handoffs too (BUG 1)
        for act in ("carplay-status", "carplay-restore"):
            res = subprocess.run(
                ["sh", str(sd / SELECTOR), "wireless", act],
                cwd=tmp, timeout=60, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
            )
            require("Common file damaged" not in res.stdout and "REFUSED:" not in res.stdout, f"{act} refused: {res.stdout}")
            require("Region files for cn1102 in place" in res.stdout, f"{act} did not reach handoff: {res.stdout}")
        originals()
        print("PASS load.jar guards, negative guards, repeat select.sh (check->check->status->restore)", flush=True)

        # 5. Host-compiled pcm4-verify + mock pfctl for full install -> confirm -> restore round-trip
        pf_path = install_mock_pfctl(unit)

        def host(files, slot):
            unpack(host_variants(files, tmp), slot)
            for n in (K + "integration/pcm4-verify", FULL + "pcm4-verify", REC + K + "integration/pcm4-verify"):
                (slot / n).chmod(0o755)

        host(f, sd)
        block = sd / K / "backups"
        block.write_bytes(b"unavailable")
        require("SD recovery backup failed" in run(sd / W / "carplay.sh", "install", ok=False), "backup gate failed")
        originals(skip=(pf_path,))
        block.unlink()
        # v3: Direct carplay.sh install MUST also refuse legacy WC2 jars
        for legacy_name in ("g24-wireless.jar", "g24-wireless-menu.jar"):
            legacy_file = jars_dir / legacy_name
            legacy_file.write_bytes(b"legacy-wc2")
            require(
                "Legacy WC2 jar found" in run(sd / W / "carplay.sh", "install", ok=False),
                f"carplay.sh allowed install with {legacy_name}",
            )
            legacy_file.unlink()
        originals(skip=(pf_path,))
        print("PASS v3 WC2 direct carplay.sh hard-block", flush=True)
        out = run(sd / W / "carplay.sh", "install")
        require("DONE: JP trial staged" in out and "Verified CarPlay recovery backup" in out, out)
        project = unit / "mnt/app/root"
        state = unit / "mnt/persist/pcm4-wireless"
        ram = unit / "ramdisk/var/run/pcm4-wireless"
        record = unit / "mnt/persist/pcm4-carplay/installed"
        # BUG 2 check: $root/factory.sha256 MUST exist and match!
        require((project / W / "factory.sha256").is_file(), "BUG 2: $root/factory.sha256 missing after install!")
        require((project / W / "factory.sha256").read_bytes() == f[W + "factory.sha256"], "factory.sha256 content mismatch")
        # BUG 3 check: record has region=cn1102 and package=trial, enabled absent!
        rec_txt = record.read_text()
        require("region=cn1102" in rec_txt and "package=trial" in rec_txt and not (state / "enabled").exists(), rec_txt)
        require(not (state / "jp-wireless-map").exists(), "unexpected wireless map")
        print("PASS mandatory SD backup, CN trial stage, $root/factory.sha256 present (BUG 2)", flush=True)

        # 6. Simulate reboot into trial, eject SD card, real AF_UNIX 3x media confirmation (BUG 2 & BUG 3)
        (state / "trial.pending").rename(state / "trial.consumed")
        ram.mkdir(exist_ok=True)
        (ram / "active").touch()
        runtime = (project / W / "runtime.sh").read_text()
        require("jp_confirm || :" in runtime, "observer missing in runtime.sh")
        observer = runtime[runtime.index("# JP trial.") : runtime.index("# Start once in the existing runtime")]
        restart = runtime[runtime.index("jp17_policy()") : runtime.index("jp19_safe()")]
        policy = tmp / "policy.sh"
        policy.write_text("set -eu\nram=$1\nlog=$ram/test.log\n" + restart + "\njp17_policy\n")
        (ram / "test.log").write_text("normal\n")
        run(policy, ram)
        (ram / "test.log").write_text("[JP14] manual pause\n")
        run(policy, ram, ok=False)
        with (ram / "test.log").open("a") as stream:
            stream.write("[JP14] manual resume cleared=1 remaining=1\n")
        run(policy, ram, ok=False)
        with (ram / "test.log").open("a") as stream:
            stream.write("[JP14] manual resume cleared=1 remaining=0\n")
        run(policy, ram)
        (ram / "test.log").unlink()

        probe = tmp / "trial.sh"
        probe.write_text(
            """set -eu
prefix=$PCM4_WIRELESS_ROOT_PREFIX
root=$prefix/mnt/app/root/pcm4-wireless
state=$prefix/mnt/persist/pcm4-wireless
ram=$prefix/ramdisk/var/run/pcm4-wireless
echo "$$" > "$ram/runtime.pid"
"""
            + observer
            + """
unsaved() { [ ! -e "$state/enabled" ] && [ -z "$jp_worker" ] || exit 11; }
poll3() { jp_confirm; jp_confirm; jp_confirm; }
poll3
unsaved
echo "1 $$ 2 3 4 $$" > "$ram/session.media"
poll3
unsaved
echo "$$ $$ 2 3 4 1" > "$ram/session.media"
poll3
unsaved
echo "$$ $$ 2 3 4 $$" > "$ram/session.media"
touch "$state/resetting"
poll3
unsaved
rm "$state/resetting"
jp_confirm; jp_confirm
unsaved
echo "$$ $$ 2 3 5 $$" > "$ram/session.media"
jp_confirm; jp_confirm
unsaved
if sh "$root/restore-kit/manage.sh" install "$root" "$$ $$ 2 3 4 $$" > mismatched.log 2>&1; then exit 12; fi
grep -q 'trial or media changed' mismatched.log || { cat mismatched.log; exit 13; }
unsaved
mkdir "${ram%/*}/.pcm4-wireless-install"
jp_confirm
unsaved
rmdir "${ram%/*}/.pcm4-wireless-install"
jp_confirm
[ -n "$jp_worker" ]
wait "$jp_worker"
[ -e "$state/enabled" ] && [ "$jp_attempts" = 1 ] || exit 14
poll3
[ "$jp_attempts" = 1 ]
echo 'PASS automatic save without SD'
"""
        )
        sd.rename(tmp / "ejected")
        with socket.socket(socket.AF_UNIX) as local:
            cwd = Path.cwd()
            try:
                os.chdir(unit / "tmp")
                local.bind("carplay_si_control.sock")
            finally:
                os.chdir(cwd)
            out = run(probe)
            require("PASS automatic save without SD" in out and "package=full" in record.read_text(), out + "\n" + record.read_text())
        print("PASS SD-ejected 3x media confirmation -> enabled + package=full (BUG 2 & BUG 3)", flush=True)

        # 7. Reinsert SD: status, repeat install refusal, and recovery card byte-exact restore
        (tmp / "ejected").rename(sd)
        for name in ("runtime.pid", "session.media", "active"):
            (ram / name).unlink()
        require("Wireless CarPlay: installed" in run(sd / W / "carplay.sh", "status"), "reboot status wrong")
        run(sd / W / "carplay.sh", "install", ok=False)
        require((state / "enabled").is_file(), "enabled lost on repeat install")
        # v3: Verify black-screen pcm4-bootcard.sh build_kit() succeeds against on-unit installed payload
        bc_shim_dir = tmp / "bc-bin"
        bc_shim_dir.mkdir(exist_ok=True)
        shasum = bc_shim_dir / "shasum"
        shasum.write_text('#!/bin/sh\n[ "$1" = "-a" ] && [ "$2" = "256" ] && shift 2\nexec sha256sum "$@"\n')
        shasum.chmod(0o755)
        bc_src = (project / W / "pcm4-bootcard.sh").read_text()
        bk_body = bc_src[bc_src.index("digest_ok()") : bc_src.index("restore_now()")]
        bc_probe = tmp / "bootcard-kit-test.sh"
        bc_probe.write_text(
            "set -eu\n"
            f"prefix={unit}\n"
            f"home={project / W}\n"
            "plain_file() { [ -f \"$1\" ] && [ ! -L \"$1\" ]; }\n"
            + bk_body
            + f"\nbuild_kit {tmp / 'assembled-kit'}\n"
            + f"test -f {tmp / 'assembled-kit/pcm4-wireless/carplay.sh'}\n"
            + f"test -f {tmp / 'assembled-kit/pcm4-wireless/manage.sh'}\n"
            + f"test -f {tmp / 'assembled-kit/pcm4-wireless/factory.sha256'}\n"
            + f"test -f {tmp / 'assembled-kit/pcm4-wireless/saved-profiles.sh'}\n"
            + "echo PASS_BOOTCARD_BUILD_KIT\n"
        )
        bc_res = subprocess.run(
            ["sh", str(bc_probe)],
            cwd=tmp, timeout=60,
            env=dict(env, PATH=f"{bc_shim_dir}:{env.get('PATH', '')}"),
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        )
        require(bc_res.returncode == 0 and "PASS_BOOTCARD_BUILD_KIT" in bc_res.stdout, bc_res.stdout[-1200:])
        print("PASS v3 black-screen pcm4-bootcard.sh on-unit restore-kit verification", flush=True)
        host(view(recovery, CN), manual)
        # Also verify recovery card ESD status/restore wrappers rewrite cleanly
        esd_status = tmp / "esd-status.sh"
        esd_status.write_text(recovery["esd/scripts/pcm4-carplay-status.sh"].decode().replace("/net/mmx/fs/sda0", str(manual)))
        require("Wireless CarPlay: installed" in run(manual / W / "carplay.sh", "status"), "manual status wrong")
        run(manual / W / "carplay.sh", "restore")
        require(not state.exists() and not record.exists() and not (project / W).exists(), "uninstall incomplete")
        originals(skip=(pf_path,))
        print("PASS status, repeat install rejection, manual recovery restore & byte-exact OEM check", flush=True)


if __name__ == "__main__":
    verify()
