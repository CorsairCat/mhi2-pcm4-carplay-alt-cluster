#!/usr/bin/env python3
"""0.7.1: a car on an earlier pcm4ac-* card (0.7.0 on) upgrades in place and restores.

    test_upgrade_patch.py OLD_CARD NEW_CARD FIRMWARE STOCK [--legacy LEGACY_VIEW]

OLD_CARD and NEW_CARD are regional cards for the same profile, both with the
pcm4ac-* names. Install with the old card (trial, then the confirmed state),
Install or upgrade with the new card: the new wireless build (daemon included)
is in place, pairing and the enabled state stay, the note names the new
version, the SD card gets a verified stock copy. Restore stock with the new
card brings back the exact stock files.

0.8.5-rc4: with --legacy (the legacy restore card as select.sh leaves it for
this profile, package_region.py --activate), an install from before 0.7.7 is
restored to exact stock by that card instead of its own.
"""
import argparse
import hashlib
import shutil
from pathlib import Path
import tempfile
from zipfile import ZipFile

from test_combined import prepare
from test_upgrade_layout import card_version, run, stock


def scenario(old_card, new_card, firmware, stock_dir, work, legacy_card=None):
    old_sd, unit, originals, environment = prepare(old_card, firmware, stock_dir, work, "PCM4_CarPlay",
                                                   sd=work / "old-sd", unit=work / "unit")
    new_sd, _, _, _ = prepare(new_card, firmware, stock_dir, work, "PCM4_CarPlay", sd=work / "new-sd",
                              unit=work / "unit")
    old_version, new_version = card_version(old_sd), card_version(new_sd)
    assert old_version != new_version, (old_version, new_version)
    etc_stock = {p.name: p.read_bytes() for p in (new_sd / "pcm4-wireless/saved-pf/stock").iterdir()}
    root = unit / "mnt/app/root/pcm4-wireless"
    state = unit / "mnt/persist/pcm4-wireless"
    run(old_sd, environment, "install", ("STEP 1 OF 2 DONE",))
    (state / "trial.pending").unlink()
    (state / "enabled").touch()
    (state / "pairing").mkdir(exist_ok=True)
    (state / "pairing/phone").write_text("kept")
    daemon = root / "wireless-daemon"
    assert daemon.read_bytes() == (old_sd / "pcm4-wireless/wireless-daemon").read_bytes()
    if before_077(old_version):
        # 0.8.5-rc3: the new card knows no wired file from before 0.7.7. The
        # install stops at the wired step with the unit's files unchanged; the
        # old card restores stock, then the new card installs fresh.
        def snapshot():
            return {p: p.read_bytes() for top in ("mnt/app", "mnt/system") for p in sorted((unit / top).rglob("*"))
                    if p.is_file() and not p.is_symlink()}
        files = snapshot()
        run(new_sd, environment, "install", ("Unknown modified file",), error="The wired step failed.")
        now = snapshot()
        assert now == files, sorted(str(p) for p in set(now) ^ set(files) | {p for p in now if p in files and now[p] != files[p]})[:5]
        print(f"v{old_version} install: upgrade stopped at the wired step, unit files unchanged:ok")
        if legacy_card:
            legacy_sd = work / "legacy-sd"
            with ZipFile(legacy_card) as archive:   # the unit model exists; only the card
                menu = archive.read("esd/Launcher-sda0.esd")
                archive.extractall(legacy_sd)
            # As prepare() does for the other cards: the host-built pcm4-verify
            # stands in for the card's QNX binary, with its checksum registered.
            verifier = new_sd / "pcm4ac-kit/integration/pcm4-verify"
            checksum = hashlib.sha256(verifier.read_bytes()).hexdigest()
            project = legacy_sd / "pcm4ac-kit"
            for target in (project / "integration/pcm4-verify", project / "wired/full/pcm4-verify"):
                shutil.copy2(verifier, target)
            with (project / "wired/known-variants.manifest").open("a") as stream:
                stream.write(f"/mnt/app/root/pcm4-projection/pcm4-verify|{checksum}\n")
            manifest = project / "wired/full/manifest"
            rows = [line.split("|") for line in manifest.read_text().splitlines()]
            for row in rows:
                if row[0] == "pcm4-verify":
                    row[3] = checksum
            manifest.write_text("".join("|".join(row) + "\n" for row in rows))
            # No install item ("Installed version and next step" stays).
            assert b'label "Restore stock"' in menu and b"pcm4-carplay-install.sh" not in menu \
                and b'label "Install or upgrade' not in menu, menu
            for script in ("pcm4-carplay-install.sh", "pcm4-carplay-alt-only.sh", "pcm4-wireless-backup.sh"):
                assert not (legacy_sd / "esd/scripts" / script).exists(), script
            run(legacy_sd, environment, "restore", ("DONE: CarPlay files are back to stock.",))
            stock(unit, originals, etc_stock)
            print(f"v{old_version} install restored to exact stock by the legacy restore card:ok")
            run(new_sd, environment, "install", ("STEP 1 OF 2 DONE",))
            run(new_sd, environment, "restore", ("DONE: CarPlay files are back to stock.",))
            stock(unit, originals, etc_stock)
            print(f"then a fresh v{new_version} install and restore:ok")
            return
        # The new card's Restore stock puts the wireless services back, then
        # stops at the old wired files; the old card finishes.
        run(new_sd, environment, "restore", ("Unknown modified file",), error="The wired restore stopped.")
        assert not root.exists()
        print(f"v{old_version} install: the v{new_version} card's Restore stock stops at the old wired files:ok")
        run(old_sd, environment, "restore", ("DONE: CarPlay files are back to stock.",))
        stock(unit, originals, etc_stock)
        print(f"v{old_version} install restored to exact stock by its own card:ok")
        run(new_sd, environment, "install", ("STEP 1 OF 2 DONE",))
        run(new_sd, environment, "restore", ("DONE: CarPlay files are back to stock.",))
        stock(unit, originals, etc_stock)
        print(f"then a fresh v{new_version} install and restore:ok")
        return
    output = run(new_sd, environment, "install", (
        f"Upgrading wireless CarPlay from v{old_version} to v{new_version}",
        "Verified CarPlay recovery backup.", f"DONE: CarPlay v{new_version}", "stays enabled and paired"))
    assert "STEP" not in output, output
    assert daemon.read_bytes() == (new_sd / "pcm4-wireless/wireless-daemon").read_bytes()
    # 0.8.0: every file of the new payload is installed with its listed digest
    # (the patched uaputl copies, pcm4ac-wifi-ap.sh, region.conf, ...).
    rows = (new_sd / "pcm4-wireless/payload.sha256").read_text().split("\n")
    rows = [r.split() for r in rows if r.strip()]
    stale = [rel for digest, rel in rows
             if not (root / rel).is_file() or hashlib.sha256((root / rel).read_bytes()).hexdigest() != digest]
    assert not stale, stale
    assert (root / "payload.sha256").read_bytes() == (new_sd / "pcm4-wireless/payload.sha256").read_bytes()
    # The boot-card watcher copy (wired lsd.sh starts it) follows the new card too.
    watcher = unit / "mnt/app/root/pcm4-bootcard"
    watched = [r for r in rows if r[1] == "pcm4-bootcard.sh"]
    assert watched and (watcher / "pcm4-bootcard.sh").is_file(), sorted(p.name for p in (unit / "mnt/app/root").iterdir())
    assert hashlib.sha256((watcher / "pcm4-bootcard.sh").read_bytes()).hexdigest() == watched[0][0], "stale watcher"
    target = unit / "mnt/app/armle/sbin/uaputl"
    if target in originals:
        build = hashlib.sha256(originals[target].read_bytes()).hexdigest()[:8]
        assert target.read_bytes() == (root / f"uaputl/{build}/uaputl").read_bytes(), "uaputl not patched by the upgrade"
        assert (root / "wired/uaputl").read_bytes() == originals[target].read_bytes(), "stock uaputl not kept"
        print(f"uaputl {build}: patched build installed by the upgrade, stock kept in wired/:ok")
    target = unit / "mnt/app/eso/bin/apps/connectionmanager"
    if target in originals:
        build = hashlib.sha256(originals[target].read_bytes()).hexdigest()[:8]
        copy = root / f"connectionmanager/{build}/connectionmanager"
        if copy.is_file():
            assert target.read_bytes() == copy.read_bytes(), "connectionmanager not patched by the upgrade"
            assert (root / "wired/connectionmanager").read_bytes() == originals[target].read_bytes(), \
                "stock connectionmanager not kept"
            print(f"connectionmanager {build}: 20 MHz build installed by the upgrade, stock kept in wired/:ok")
        else:
            assert target.read_bytes() == originals[target].read_bytes(), "a 20 MHz build was changed"
    uaputl = sorted(rel for _, rel in rows if rel.startswith("uaputl/"))
    print(f"all {len(rows)} payload files installed with their digests (uaputl: {', '.join(uaputl) or 'none'}):ok")
    assert (state / "enabled").is_file() and (state / "pairing/phone").read_text() == "kept"
    names = {p.name for p in root.iterdir()}
    assert not any(n.startswith("cn-") for n in names), sorted(names)
    text = (unit / "mnt/app/root/pcm4ac-INSTALLED.txt").read_text()
    assert f"version={new_version}" in text, text
    print(f"v{old_version} install upgraded to v{new_version}, new daemon in place, pairing kept:ok")
    run(new_sd, environment, "restore", ("DONE: CarPlay files are back to stock.",))
    stock(unit, originals, etc_stock)
    print(f"upgraded install restored to exact stock by the v{new_version} card:ok")


def before_077(version):
    parts = version.split("-")[0].split(".")
    if len(parts) < 2 or not all(p.isdigit() for p in parts):
        return True
    major, minor, patch = (int(p) for p in (parts + ["0"])[:3])
    return (major, minor, patch) < (0, 7, 7)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("old_card", "new_card", "firmware", "stock"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--legacy", type=Path, help="legacy restore card view for this profile")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="pcm4ac-patch-") as temporary:
        scenario(args.old_card, args.new_card, args.firmware, args.stock, Path(temporary), args.legacy)
    print("PASS: in-place upgrade between pcm4ac-* cards and restore")


if __name__ == "__main__":
    main()
