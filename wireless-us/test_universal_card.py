#!/usr/bin/env python3
"""Universal card: firmware-identity profile selection (pcm4-select/select.sh,
identity-check.sh) and the per-boot identity gate in boot.sh.

    test_universal_card.py UNIVERSAL.zip --card PROFILE=REGION_CARD.zip ...
        --fixture PROFILE=FILES_DIR ... --mifs PROFILE=INVENTORY.json ...

FILES_DIR is an extracted app partition (eso/, armle/, root/ ...) of the
profile's firmware; INVENTORY.json the mifs inventory (sha256 of ifs files).
Rows with a firmware file in FILES_DIR (or the card's factory PF profiles) are
tested with those real files. The others (ifs and /etc files) are first checked
against the inventory or region config, then replaced by a synthetic file whose
hash is written into this test's copy of the profile's manifest.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from zipfile import ZipFile

from package_region import REGIONS, UNIVERSAL, activate, load_conf, REGION_KEYS
from card_zip import checked_card

SELECT = "pcm4-select"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def rows_of(text):
    rows = []
    for line in text.splitlines():
        if line and not line.startswith("#"):
            kind, path, values = line.split(" ")
            rows.append((kind, path, values.split(",")))
    return rows


class Unit:
    """A fixture unit root for one profile."""

    def __init__(self, root, profile, card_dir, fixture, synthetic):
        self.root, self.profile = root, profile
        # Every unit has /tmp (the identity size record goes there).
        (root / "tmp").mkdir(parents=True, exist_ok=True)
        self.rows = rows_of((card_dir / SELECT / "profiles" / profile / "identity.manifest").read_text())
        for kind, path, values in self.rows:
            if kind == "opt":
                continue
            target = self.path(path)
            target.parent.mkdir(parents=True, exist_ok=True)
            if path in synthetic:
                target.write_bytes(synthetic[path])
            elif path.startswith("/mnt/system/etc/pf"):
                shutil.copyfile(card_dir / SELECT / "profiles" / profile / "files/pcm4-wireless/saved-pf/stock"
                                / Path(path).name, target)
            else:
                shutil.copyfile(fixture / path[len("/mnt/app/"):], target)
            assert sha(target.read_bytes()) in values, (profile, path)

    def path(self, path):
        return self.root / path.lstrip("/")


def snapshot(sd):
    state = {}
    for tree in ("pcm4ac-kit", "pcm4-wireless"):
        for path in sorted((sd / tree).rglob("*")):
            if path.is_file():
                state[str(path.relative_to(sd))] = sha(path.read_bytes())
    return state


def run_select(sd, unit_root, *args, marker=None, env_extra=None):
    env = dict(os.environ, PCM4_SELECT_ROOT_PREFIX=str(unit_root),
               PCM4_SELECT_RCC_MARKER=str(marker or sd / "no-MIBRoot"))
    env.update(env_extra or {})
    result = subprocess.run(["/bin/sh", str(sd / SELECT / "select.sh"), *args], env=env,
                            capture_output=True, text=True, timeout=120)
    return result.returncode, result.stdout + result.stderr


def expect_refusal(sd, unit_root, reason, mismatch=None):
    before = snapshot(sd)
    code, output = run_select(sd, unit_root, "check", "check", "--mmx")
    assert code != 0 and "REFUSED:" in output and "Nothing was changed." in output, (reason, output)
    assert not output.startswith("Region:"), (reason, output)
    assert snapshot(sd) == before, f"{reason}: the SD trees changed"
    report = (sd / SELECT / "detected.txt").read_text()
    for profile in UNIVERSAL:
        assert f"== profile {profile} (" in report, (reason, report)
    if mismatch:
        assert any(line.startswith(("MISMATCH", "MISSING")) and f" {mismatch}" in line
                   for line in report.splitlines()), (reason, report)
    return output


def expect_match(sd, unit_root, profile, label):
    code, output = run_select(sd, unit_root, "check", "check", "--mmx")
    assert code == 0, output
    first = output.splitlines()[0]
    assert first.startswith(f"Region: {label} (") and f"({profile})" in first, output
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("universal", type=Path)
    parser.add_argument("--card", action="append", default=[], help="PROFILE=single-region card zip")
    parser.add_argument("--fixture", action="append", default=[], help="PROFILE=extracted app files dir")
    parser.add_argument("--mifs", action="append", default=[], help="PROFILE=mifs inventory.json")
    args = parser.parse_args()
    cards = dict(item.split("=", 1) for item in args.card)
    fixtures = {k: Path(v) for k, v in (item.split("=", 1) for item in args.fixture)}
    mifs = {k: Path(v) for k, v in (item.split("=", 1) for item in args.mifs)}
    assert set(cards) == set(fixtures) == set(mifs) == set(UNIVERSAL)

    universal = checked_card(args.universal)
    with tempfile.TemporaryDirectory(prefix="pcm4-universal-") as temporary:
        work = Path(temporary)
        sd = work / "sd"
        with ZipFile(args.universal) as archive:
            archive.extractall(sd)
        for path in sd.rglob("*.sh"):
            path.chmod(0o755)
        # The region trees hold only shared files until a check places a profile.
        for profile in UNIVERSAL:
            for line in (sd / SELECT / "profiles" / profile / "overlay.sha256").read_text().splitlines():
                rel = line.split(" ", 1)[1]
                assert not (sd / rel).exists(), f"{rel} is active before any check"

        # Static: every row that this test cannot back with a firmware file
        # carries the value of the firmware inventory or of the region config.
        synthetic = {}
        for profile in UNIVERSAL:
            conf = load_conf(REGIONS / f"{profile}.conf", REGION_KEYS)
            inventory = {e.get("path", e.get("name")): e.get("sha256") for e in json.loads(mifs[profile].read_text())["entries"]}
            manifest = sd / SELECT / "profiles" / profile / "identity.manifest"
            text = manifest.read_text()
            rows = rows_of(text)
            assert len({p for _, p, _ in rows}) == len(rows), f"{profile}: a path is listed twice"
            real = {"/ifs/lsd.jxe": inventory["ifs/lsd.jxe"], "/eso/lib/libutil.so": inventory["eso/lib/libutil.so"]}
            assert "/etc/mm/iap2.cfg" not in {p for _, p, _ in rows}, f"{profile}: iap2.cfg is not an identity row (r6b)"
            synthetic[profile] = {}
            for kind, path, values in rows:
                if path in real:
                    assert values == [real[path]], (profile, path, values)
                    data = f"synthetic {profile} {path}\n".encode()
                    synthetic[profile][path] = data
                    text = text.replace(f"{kind} {path} {values[0]}\n", f"{kind} {path} {sha(data)}\n")
            manifest.write_text(text)
            # Region files in the card's overlay are byte-identical to the region card's.
            region = checked_card(Path(cards[profile]))
            for line in (sd / SELECT / "profiles" / profile / "overlay.sha256").read_text().splitlines():
                digest, rel = line.split(" ", 1)
                assert sha(region[rel][0]) == digest, (profile, rel)
        print("PASS: identity rows match firmware inventories/config; overlays equal the region cards")

        units = {}
        for profile in UNIVERSAL:
            units[profile] = Unit(work / f"unit-{profile}", profile, sd, fixtures[profile], synthetic[profile])

        labels = {}
        for profile in UNIVERSAL:
            text = (sd / SELECT / "profiles" / profile / "profile.conf").read_text()
            labels[profile] = text.split("label=", 1)[1].splitlines()[0]

        # Detection picks each profile on its own fixture; activation equals the
        # region card (pcm4ac-kit/, pcm4-wireless/) and the host model; switching
        # the same SD to the other car leaves none of the first profile's files.
        for order in (UNIVERSAL, tuple(reversed(UNIVERSAL))):
            for profile in order:
                output = expect_match(sd, units[profile].root, profile, labels[profile])
                assert "no other profile matches" in output
                region = checked_card(Path(cards[profile]))
                expected = {name: sha(data) for name, (data, _) in region.items()
                            if name.startswith(("pcm4ac-kit/", "pcm4-wireless/"))}
                assert snapshot(sd) == expected, f"{profile}: activated trees differ from the region card"
                model = activate(universal, profile)
                assert {n: sha(d) for n, (d, _) in model.items() if n.startswith(("pcm4ac-kit/", "pcm4-wireless/"))} \
                    == expected
                foreign = {line.split(" ")[0] for other in UNIVERSAL if other != profile for line in
                           (sd / SELECT / "profiles" / other / "overlay.sha256").read_text().splitlines()}
                own = {line.split(" ")[0] for line in
                       (sd / SELECT / "profiles" / profile / "overlay.sha256").read_text().splitlines()}
                assert not (set(snapshot(sd).values()) & (foreign - own)), f"{profile}: other profile's file active"
                assert (sd / SELECT / "detected.txt").read_text().splitlines()[0] == output.splitlines()[0]
        print(f"PASS: each fixture selects its own profile ({', '.join(UNIVERSAL)}); SD trees equal each "
              "region card; switching cars removes the other profiles' files")

        # Refusals, each before any SD change.
        empty = work / "unit-empty"
        empty.mkdir()
        expect_refusal(sd, empty, "unknown unit", "/mnt/app/eso/lib/libairplay.so")
        cn, us = UNIVERSAL[:2]
        mixed = work / "unit-mixed"
        shutil.copytree(units[cn].root, mixed)
        shutil.copyfile(units[us].path("/mnt/app/eso/lib/libairplay.so"), mixed / "mnt/app/eso/lib/libairplay.so")
        expect_refusal(sd, mixed, "mixed CN/US files", "/mnt/app/eso/lib/libairplay.so")
        shutil.rmtree(mixed)
        # P1502 shares libairplay and the iAP2 files with US: one P1502 file
        # on a US unit (or the reverse) must match neither profile.
        p1502 = "mu1502"
        if p1502 in UNIVERSAL:
            for base, donor in ((us, p1502), (p1502, us)):
                for path in ("/mnt/app/eso/bin/apps/btstack", "/mnt/app/eso/bin/apps/smartphone_integrator",
                             "/mnt/app/eso/bin/apps/dio_manager", "/eso/lib/libutil.so", "/ifs/lsd.jxe"):
                    shutil.copytree(units[base].root, mixed)
                    target = mixed / path.lstrip("/")
                    target.write_bytes(units[donor].path(path).read_bytes())
                    expect_refusal(sd, mixed, f"{base} unit with {donor} {path}", path)
                    shutil.rmtree(mixed)
        # ER shares mm-ipod, the iAP2 driver and client and lsd.sh with US:
        # any one of its own firmware files on a US unit (or the reverse)
        # must match neither profile.
        er = "mu1394"
        if er in UNIVERSAL:
            for base, donor in ((us, er), (er, us)):
                for path in ("/mnt/app/eso/lib/libairplay.so", "/mnt/app/armle/lib/libnvss_video.so",
                             "/mnt/app/root/lib-target/libnvmedia_audio.so", "/mnt/app/eso/bin/apps/btstack",
                             "/mnt/app/eso/bin/apps/smartphone_integrator", "/mnt/app/eso/bin/apps/dio_manager",
                             "/eso/lib/libutil.so", "/ifs/lsd.jxe", "/mnt/system/etc/pf.conf"):
                    shutil.copytree(units[base].root, mixed)
                    target = mixed / path.lstrip("/")
                    target.write_bytes(units[donor].path(path).read_bytes())
                    expect_refusal(sd, mixed, f"{base} unit with {donor} {path}", path)
                    shutil.rmtree(mixed)
        # 0.7.5: mu0816 is the MU0815 code relinked and mu1101 the MU1394 code
        # relinked. Each shares libairplay, NvSS, NvMedia, mm-ipod, the iAP2
        # files, lsd.sh and the PF profiles with its parent: any one of its own
        # files on a parent unit (or the reverse) must match neither profile.
        # 0.7.14: mu0818 (the MU0815 code rebuilt) shares libutil with MU0815
        # and differs in NvSS; from MU0816 it differs in libutil, not NvSS.
        # 0.7.20: mu1022 is the MU1101 code relinked (own libutil too).
        # 0.8.0: mu1302 too (own libutil; its iap2.cfg differs as well).
        relinked = ("/mnt/app/eso/bin/apps/btstack", "/mnt/app/eso/bin/apps/smartphone_integrator",
                    "/mnt/app/eso/bin/apps/dio_manager", "/ifs/lsd.jxe")
        for child, parent, own in (("mu0816", cn, ("/eso/lib/libutil.so",)),
                                   ("mu1101", er, ("/eso/lib/libutil.so",)),
                                   ("mu0818", cn, ("/mnt/app/armle/lib/libnvss_video.so",)),
                                   ("mu0818", "mu0816", ("/eso/lib/libutil.so",)),
                                   ("mu1022", "mu1101", ("/eso/lib/libutil.so",)),
                                   ("mu1302", "mu1101", ("/eso/lib/libutil.so",)),
                                   ("mu1302", "mu1022", ("/eso/lib/libutil.so",))):
            if child in UNIVERSAL and parent in UNIVERSAL:
                for base, donor in ((parent, child), (child, parent)):
                    for path in relinked + own:
                        shutil.copytree(units[base].root, mixed)
                        target = mixed / path.lstrip("/")
                        target.write_bytes(units[donor].path(path).read_bytes())
                        expect_refusal(sd, mixed, f"{base} unit with {donor} {path}", path)
                        shutil.rmtree(mixed)
        twin = sd / SELECT / "profiles" / f"{cn}-twin"
        shutil.copytree(sd / SELECT / "profiles" / cn, twin)
        (twin / "profile.conf").write_text("label=twin\n")
        output = expect_refusal(sd, units[cn].root, "two profiles match")
        assert "matches 2 firmware profiles" in output
        shutil.rmtree(twin)
        print("PASS: unknown, mixed and doubly matching units are refused before any change")

        checked = 0
        for profile in UNIVERSAL:
            unit = units[profile]
            expect_match(sd, unit.root, profile, labels[profile])
            for kind, path, values in unit.rows:
                target = unit.path(path)
                if kind == "opt":
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(b"not a known variant\n")
                    expect_refusal(sd, unit.root, f"{profile} {path} foreign", path)
                    target.unlink()
                else:
                    original = target.read_bytes()
                    target.write_bytes(original + b"\0")
                    expect_refusal(sd, unit.root, f"{profile} {path} changed", path)
                    target.unlink()
                    expect_refusal(sd, unit.root, f"{profile} {path} missing", path)
                    target.write_bytes(original)
                checked += 1
            expect_match(sd, unit.root, profile, labels[profile])
        print(f"PASS: each of {checked} identity rows, changed (or foreign when optional) and missing, "
              "is refused for its profile")

        # Known installed variants are accepted; the HMI and iAP2 overlays are
        # followed to the files the unit really runs from.
        for profile in UNIVERSAL:
            unit = units[profile]
            card = checked_card(Path(cards[profile]))
            for line in card["pcm4ac-kit/wired/full/manifest"][0].decode().splitlines():
                name, destination = line.split("|")[:2]
                target = unit.path(destination)
                saved = target.read_bytes() if target.exists() else None
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(card[f"pcm4ac-kit/wired/full/{name}"][0])
                expect_match(sd, unit.root, profile, labels[profile])
                if saved is None:
                    target.unlink()
                else:
                    target.write_bytes(saved)
            for service in ("btstack", "smartphone_integrator"):
                target = unit.path(f"/mnt/app/eso/bin/apps/{service}")
                factory = target.read_bytes()
                wired = unit.path(f"/mnt/app/root/pcm4-wireless/wired/{service}")
                wired.parent.mkdir(parents=True, exist_ok=True)
                wired.write_bytes(factory)
                target.write_bytes(card[f"pcm4-wireless/dispatch/{service}"][0])
            expect_match(sd, unit.root, profile, labels[profile])
            for service in ("btstack", "smartphone_integrator"):
                unit.path(f"/mnt/app/eso/bin/apps/{service}").write_bytes(
                    unit.path(f"/mnt/app/root/pcm4-wireless/wired/{service}").read_bytes())
            shutil.rmtree(unit.path("/mnt/app/root/pcm4-wireless"))
            lsd = unit.path("/mnt/app/eso/hmi/lsd")
            (lsd / "development_activated").write_bytes(b"")
            (lsd / "lsd.jxe").write_bytes(unit.path("/ifs/lsd.jxe").read_bytes())
            unit.path("/ifs/lsd.jxe").write_bytes(b"not used in development mode\n")
            expect_match(sd, unit.root, profile, labels[profile])
            (lsd / "lsd.jxe").write_bytes(b"other development image\n")
            expect_refusal(sd, unit.root, f"{profile} development jxe", "/ifs/lsd.jxe")
            unit.path("/ifs/lsd.jxe").write_bytes(synthetic[profile]["/ifs/lsd.jxe"])
            (lsd / "development_activated").unlink()
            (lsd / "lsd.jxe").unlink()
            # r6b: a per-car iap2.cfg (stock, saved copy or overlay) never decides.
            cfg = unit.path("/etc/mm/iap2.cfg")
            original = cfg.read_bytes() if cfg.exists() else None
            cfg.parent.mkdir(parents=True, exist_ok=True)
            cfg.write_bytes(b"[accessory]\nthis car's own stock config\n")
            expect_match(sd, unit.root, profile, labels[profile])
            stock = unit.path("/ramdisk/var/run/pcm4-iap2/iap2.stock.cfg")
            stock.parent.mkdir(parents=True)
            stock.write_bytes(b"changed\n")
            cfg.write_bytes(b"overlay for this boot\n")
            expect_match(sd, unit.root, profile, labels[profile])
            shutil.rmtree(stock.parent.parent.parent.parent)
            if original is None:
                cfg.unlink()
            else:
                cfg.write_bytes(original)
            expect_match(sd, unit.root, profile, labels[profile])
        print("PASS: wired/wireless installed variants accepted; development JXE followed; any iap2.cfg accepted")

        # r6d: r5's per-boot link makes the mm-ipod path read as our launcher
        # (seen in the CN K1703 export). The RAM stock copy is checked then.
        for profile in UNIVERSAL:
            unit = units[profile]
            assert any(k == "ipod" and p == "/mnt/app/armle/usr/sbin/mm-ipod" for k, p, _ in unit.rows), profile
            path = unit.path("/mnt/app/armle/usr/sbin/mm-ipod")
            stock_bytes = path.read_bytes()
            launcher = unit.path("/mnt/app/root/pcm4-wireless/pcm4-mm-ipod")
            stock_copy = unit.path("/ramdisk/var/run/pcm4-iap2/mm-ipod.stock")
            launcher.parent.mkdir(parents=True, exist_ok=True)
            stock_copy.parent.mkdir(parents=True, exist_ok=True)
            launcher.write_bytes(b"launcher\n")
            path.write_bytes(b"launcher\n")
            # The link with no stock copy: refused.
            expect_refusal(sd, unit.root, f"{profile} mm-ipod link without stock copy", "/mnt/app/armle/usr/sbin/mm-ipod")
            stock_copy.write_bytes(stock_bytes)
            expect_match(sd, unit.root, profile, labels[profile])
            # A stock copy that is not the stock build: refused.
            stock_copy.write_bytes(stock_bytes + b"\0")
            expect_refusal(sd, unit.root, f"{profile} mm-ipod changed stock copy", "/mnt/app/armle/usr/sbin/mm-ipod")
            # A copy present but the path is neither stock nor our launcher: refused.
            stock_copy.write_bytes(stock_bytes)
            path.write_bytes(b"something else\n")
            expect_refusal(sd, unit.root, f"{profile} mm-ipod foreign with stock copy", "/mnt/app/armle/usr/sbin/mm-ipod")
            path.write_bytes(stock_bytes)
            stock_copy.unlink()
            launcher.unlink()
            expect_match(sd, unit.root, profile, labels[profile])
        print("PASS: mm-ipod read through the r5 launcher link is checked by its stock RAM copy; "
              "no copy, a changed copy or a foreign file is refused")

        # On RCC the check runs on MMX and the action goes on only after a match.
        bin_dir = work / "bin"
        bin_dir.mkdir()
        (bin_dir / "on").write_text('#!/bin/sh\n[ "$1" = -f ] && [ "$2" = mmx ] || exit 9\nshift 2\nexec "$@"\n')
        (bin_dir / "on").chmod(0o755)
        marker = work / "MIBRoot"
        marker.write_bytes(b"")
        env = {"PATH": f"{bin_dir}:{os.environ['PATH']}"}
        code, output = run_select(sd, units[cn].root, "check", marker=marker, env_extra=env)
        assert code == 0 and output.startswith(f"Region: {labels[cn]}"), output
        code, output = run_select(sd, empty, "check", marker=marker, env_extra=env)
        assert code != 0 and "REFUSED" in output, output
        print("PASS: RCC launch checks on MMX and stops unless the MMX check matched")

        # r6c: SD1 mounted read-only (errno 30). select.sh remounts it like
        # Verify SD1 writes: local remount, then SD1's own device from df.
        select_dir = sd / SELECT
        mount_log = work / "mount.log"
        mock_mount = work / "mock-mount"
        mock_mount.write_text(
            "#!/bin/sh\n"
            f'echo "$*" >> "{mount_log}"\n'
            'case "$MOCK_SD:$*" in\n'
            f'  uw:"-uw /fs/sda0") chmod 755 "{select_dir}"; exit 0 ;;\n'
            f'  dev:"-o remount,rw /dev/sd0t11 /fs/sda0") chmod 755 "{select_dir}"; exit 0 ;;\n'
            "esac\nexit 1\n")
        mock_df = work / "mock-df"
        mock_df.write_text("#!/bin/sh\necho 'Filesystem 1k-blocks Used Avail Capacity Mounted on'\n"
                           "echo '/dev/hd0t177 1000 10 990 1% /mnt/app'\n"
                           "echo '/dev/sd0t11 1000 10 990 1% /fs/sda0'\n")
        for mock in (mock_mount, mock_df):
            mock.chmod(0o755)
        mount_env = {"PCM4_SELECT_MOUNT": str(mock_mount), "PCM4_SELECT_DF": str(mock_df)}
        try:
            for mode, expected in (("uw", ["-uw /fs/sda0"]),
                                   ("dev", ["-uw /fs/sda0", "-o remount,rw /dev/sd0t11 /fs/sda0"])):
                mount_log.write_text("")
                select_dir.chmod(0o555)
                code, output = run_select(sd, units[cn].root, "check", "check", "--mmx",
                                          env_extra={**mount_env, "MOCK_SD": mode})
                assert code == 0 and "remounting it writable" in output, (mode, output)
                assert f"Region: {labels[cn]}" in output and "cannot create" not in output, (mode, output)
                assert mount_log.read_text().splitlines() == expected, (mode, mount_log.read_text())
            # Neither remount helps: refused before any change, plain message.
            (select_dir / "detected.txt").write_text(f"Region files for {cn} in place (stale).\n")
            before = snapshot(sd)
            select_dir.chmod(0o555)
            code, output = run_select(sd, units[cn].root, "check", "check", "--mmx",
                                      env_extra={**mount_env, "MOCK_SD": "none"})
            assert code == 2 and "REFUSED: SD1 is read-only" in output, output
            assert "cannot create" not in output and "Region:" not in output, output
            assert snapshot(sd) == before
            # From RCC, a stale success report of an earlier run never counts.
            code, output = run_select(sd, units[cn].root, "check", marker=marker,
                                      env_extra={**env, **mount_env, "MOCK_SD": "none"})
            assert code != 0 and "REFUSED: SD1 is read-only" in output, output
            assert (select_dir / "detected.txt").read_text().endswith("(stale).\n")
        finally:
            select_dir.chmod(0o755)
        code, output = run_select(sd, units[cn].root, "check", marker=marker, env_extra=env)
        assert code == 0 and output.startswith(f"Region: {labels[cn]}"), output
        assert f"run=" in (select_dir / "detected.txt").read_text()
        print("PASS: read-only SD1 remounted (local, then device from df); refused plainly when it "
              "stays read-only; a stale report never counts")

        # Per-boot gate in boot.sh: wireless only while every file still matches.
        for profile in UNIVERSAL:
            unit = units[profile]
            root = unit.path("/mnt/app/root/pcm4-wireless")
            (root / "wireless").mkdir(parents=True)
            (root / "wired").mkdir()
            for name in ("boot.sh", "identity-check.sh"):
                shutil.copyfile(sd / "pcm4-wireless" / name, root / name)
            shutil.copyfile(sd / SELECT / "profiles" / profile / "identity.manifest", root / "identity.manifest")
            for service in ("btstack", "smartphone_integrator"):
                # The saved factory services (an ARM binary: the host cannot run it).
                shutil.copyfile(unit.path(f"/mnt/app/eso/bin/apps/{service}"), root / "wired" / service)
            (root / "wireless/btstack").write_text("#!/bin/sh\necho wireless-btstack\n")
            (root / "wireless/btstack").chmod(0o755)
            state = unit.path("/mnt/persist/pcm4-wireless")
            state.mkdir(parents=True)
            (state / "enabled").write_bytes(b"")
            ram = unit.path("/ramdisk/var/run/pcm4-wireless")
            ram.parent.mkdir(parents=True, exist_ok=True)

            def boot():
                if ram.exists():
                    shutil.rmtree(ram)
                result = subprocess.run(["/bin/sh", str(root / "boot.sh"), "btstack"], capture_output=True,
                                        text=True, timeout=60, env=dict(os.environ, PCM4_WIRELESS_ROOT_PREFIX=str(unit.root)))
                wireless = result.stdout.strip() == "wireless-btstack"
                assert wireless == (ram / "active").exists(), result
                return "wireless-btstack" if wireless else "wired-btstack", (ram / "runtime.log").read_text()

            out, log = boot()
            assert out == "wireless-btstack" and "all firmware files match" in log, (out, log)
            for path in ("/mnt/app/eso/lib/libairplay.so", "/eso/lib/libutil.so", "/mnt/app/eso/bin/apps/dio_manager"):
                target = unit.path(path)
                original = target.read_bytes()
                target.write_bytes(original + b"update")
                out, log = boot()
                assert out == "wired-btstack" and "Staying wired (stock)" in log and f"MISMATCH need {path}" in log, \
                    (out, log)
                target.write_bytes(original)
            (root / "identity.manifest").unlink()
            out, log = boot()
            assert out == "wired-btstack" and "no identity.manifest" in log, (out, log)
            shutil.rmtree(unit.path("/mnt/app/root/pcm4-wireless"))
            shutil.rmtree(unit.path("/mnt/persist"))
            shutil.rmtree(unit.path("/ramdisk"))
        print("PASS: boot.sh starts wireless only while every identity file matches; a changed file boots wired")


if __name__ == "__main__":
    main()
