#!/usr/bin/env python3
"""0.7.0: a car installed with an older card (cn-* names) upgrades and restores,
also when the wired or the wireless step of the upgrade stops (then Install again).

    test_upgrade_layout.py OLD_CARD NEW_CARD FIRMWARE STOCK

OLD_CARD is a 0.6.17 regional card (cn-* names), NEW_CARD the 0.7.0 one
(pcm4ac-* names), both for the same profile. On one host unit model:
  A. Install with the old card (trial, then the confirmed state), then
     Install or upgrade with the new card: the build swaps to the new names,
     pairing and the enabled state stay, the saved firewall carries over, the
     SD card gets a verified stock copy and the note file is written.
     Restore stock with the new card brings back the exact stock files.
  B. Install with the old card, then Restore stock straight from the new card.
  C. installed_file picks the old name only when the new one is absent.
"""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

from test_combined import prepare
from wired_names import OLD_NAME


def run(sd, environment, action, expect=(), error=None):
    result = subprocess.run(["sh", str(sd / "pcm4-wireless/carplay.sh"), action], env=environment,
                            text=True, capture_output=True, timeout=120)
    output = result.stdout + result.stderr
    assert (result.returncode != 0) == bool(error), (action, output)
    for text in expect + ((error,) if error else ()):
        assert text in output, (action, text, output)
    return output


def installed(unit, environment, sd, name):
    script = f'root={unit}/mnt/app/root/pcm4-wireless; card={sd}/pcm4-wireless; . "$card/qnx-tools.sh"; ' \
             f'installed_file {name}'
    return subprocess.run(["sh", "-c", script], env=environment, text=True, capture_output=True,
                          check=True).stdout.strip()


def old_install(old_sd, unit, environment):
    root = unit / "mnt/app/root/pcm4-wireless"
    state = unit / "mnt/persist/pcm4-wireless"
    run(old_sd, environment, "install", ("STEP 1 OF 2 DONE",))
    # The trial boot and its confirmation (manage.sh install is covered by
    # test_saved_firewall.py): the confirmed state, as test_combined.py models it.
    (state / "trial.pending").unlink()
    (state / "enabled").touch()
    (state / "pairing").mkdir(exist_ok=True)
    (state / "pairing/phone").write_text("kept")
    names = {p.name for p in root.iterdir()}
    assert "cn-hmi-callback" in names and "cn-firewall.sh" in names and not any(
        n.startswith("pcm4ac-") for n in names), sorted(names)
    assert not (unit / "mnt/app/root/pcm4ac-INSTALLED.txt").exists()
    return root, state


def stock(unit, originals, etc_stock):
    assert all(target.read_bytes() == source.read_bytes() for target, source in originals.items())
    etc = unit / "mnt/system/etc"
    assert {n: (etc / n).read_bytes() for n in etc_stock} == etc_stock
    assert not (etc / "pcm4-carplay-pf.conf").exists()
    for gone in ("mnt/app/root/pcm4-wireless", "mnt/persist/pcm4-wireless", "mnt/persist/pcm4-carplay",
                 "mnt/app/root/pcm4ac-INSTALLED.txt", "mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar"):
        assert not (unit / gone).exists(), gone


def card_version(sd):
    for line in (sd / "pcm4-wireless/region.conf").read_text().splitlines():
        if line.startswith("version="):
            return line.split("=", 1)[1].strip()
    raise AssertionError("no version= in the card")


def scenario(old_card, new_card, firmware, stock_dir, work, upgrade):
    old_sd, unit, originals, environment = prepare(old_card, firmware, stock_dir, work, "PCM4_CarPlay",
                                                   sd=work / "old-sd", unit=work / "unit")
    new_sd, _, _, _ = prepare(new_card, firmware, stock_dir, work, "PCM4_CarPlay", sd=work / "new-sd",
                              unit=work / "unit")
    new_version = card_version(new_sd)
    etc_stock = {p.name: p.read_bytes() for p in (new_sd / "pcm4-wireless/saved-pf/stock").iterdir()}
    root, state = old_install(old_sd, unit, environment)
    apps = unit / "mnt/app/eso/bin/apps"
    note = unit / "mnt/app/root/pcm4ac-INSTALLED.txt"
    jar = unit / "mnt/app/eso/hmi/lsd/jars/pcm4-cluster-addon.jar"
    old_jar = jar.read_bytes()
    new_jar = (new_sd / "pcm4ac-kit/wired/full/pcm4-cluster-addon.jar").read_bytes()
    if upgrade == "wired-fails":
        # The wired step stops (a damaged add-on on the card): its recovery keeps the
        # 0.6.17 add-on and the wireless build was not touched, so both stay 0.6.17.
        staged = new_sd / "pcm4ac-kit/wired/full/pcm4-cluster-addon.jar"
        staged.write_bytes(new_jar + b"x")
        run(new_sd, environment, "install", error="The wired step failed.")
        staged.write_bytes(new_jar)
        assert jar.read_bytes() == old_jar
        names = {p.name for p in root.iterdir()}
        assert "cn-hmi-callback" in names and not any(n.startswith("pcm4ac-") for n in names), sorted(names)
        assert (state / "enabled").is_file() and (state / "pairing/phone").read_text() == "kept"
        print("wired step failed: 0.6.17 add-on and 0.6.17 wireless build kept together:ok")
    if upgrade == "wireless-fails":
        # The wireless swap stops after the wired step: the new add-on runs with the
        # 0.6.17 build, whose switch file (cn-hmi-callback) it also reads.
        blocker = root.parent / "pcm4-wireless.new"
        blocker.write_text("in the way")
        run(new_sd, environment, "install", error="The wireless upgrade stopped. Wired CarPlay works")
        blocker.unlink()
        assert jar.read_bytes() == new_jar
        names = {p.name for p in root.iterdir()}
        assert "cn-hmi-callback" in names and not any(n.startswith("pcm4ac-") for n in names), sorted(names)
        assert (state / "enabled").is_file() and (state / "pairing/phone").read_text() == "kept"
        print("wireless step failed: new add-on with the 0.6.17 build (cn-* switch files):ok")
    if upgrade:
        assert installed(unit, environment, new_sd, "firewall.rules").endswith("/cn-firewall.rules")
        backups = new_sd / "pcm4ac-kit/backups"
        for old in backups.iterdir() if backups.is_dir() else ():
            if old.name.startswith("carplay-"):
                shutil.rmtree(old)
        output = run(new_sd, environment, "install", (
            f"Upgrading wireless CarPlay from v0.6.17 to v{new_version}", "Verified CarPlay recovery backup.",
            f"DONE: CarPlay v{new_version}", "stays enabled and paired"))
        assert "STEP" not in output, output
        assert jar.read_bytes() == new_jar
        names = {p.name for p in root.iterdir()}
        assert not any(n.startswith("cn-") for n in names), sorted(names)
        assert {"pcm4ac-hmi-callback", "pcm4ac-firewall.sh", "pcm4ac-firewall.rules", "pcm4ac-build"} <= names, sorted(names)
        assert (state / "enabled").is_file() and (state / "pairing/phone").read_text() == "kept"
        rules = (new_sd / "pcm4-wireless/pcm4ac-firewall.rules").read_bytes()
        assert (unit / "mnt/system/etc/pcm4-carplay-pf.conf").read_bytes() == rules
        for name in ("btstack", "smartphone_integrator"):
            assert (apps / name).read_bytes() == (root / "dispatch" / name).read_bytes(), name
        copies = [p for p in backups.iterdir() if p.name.startswith("carplay-")]
        assert len(copies) == 1, copies
        for name in ("btstack", "smartphone_integrator"):
            assert (copies[0] / "wireless" / name).read_bytes() == (stock_dir / name).read_bytes(), name
        text = note.read_text()
        assert f"version={new_version}" in text and "package=full" in text and "[wireless]" in text, text
        assert installed(unit, environment, new_sd, "firewall.rules").endswith("/pcm4ac-firewall.rules")
        # No development name is left on the unit (the archived 0.6.17 files in
        # pcm4-backup-* are the wired installer's recovery copies).
        left = [str(p.relative_to(unit)) for p in (unit / "mnt").rglob("*") if OLD_NAME.search(p.name.encode())]
        assert not [p for p in left if "/pcm4-backup-" not in p], left
        projection = unit / "mnt/app/root/pcm4-projection"
        assert (projection / "complete-install").read_text() == "wired\n"
        assert (projection / "settings-enabled").is_file() and (projection / "page-enabled").is_file()
        print("old (cn-*) install upgraded to pcm4ac-* names, pairing kept, SD copy and note written:ok")
    if upgrade is None:
        # The receipt on the unit is lost: the 0.6.17 card's own one, still on
        # this SD card, finds the stock backup.
        (unit / "mnt/app/root/pcm4-projection/backup-path").unlink()
        shutil.copytree(old_sd / "pcm4-tests/state", new_sd / "pcm4-tests/state")
    run(new_sd, environment, "restore", ("DONE: CarPlay files are back to stock.",))
    stock(unit, originals, etc_stock)
    print((f"upgraded ({upgrade})" if upgrade else "old (cn-*)") + f" install restored to exact stock by the v{new_version} card:ok")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("old_card", "new_card", "firmware", "stock"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    for upgrade in ("plain", "wired-fails", "wireless-fails", None):
        with tempfile.TemporaryDirectory(prefix="pcm4ac-upgrade-") as temporary:
            scenario(args.old_card, args.new_card, args.firmware, args.stock, Path(temporary), upgrade)
    print("PASS: 0.6.17 -> new card upgrade and restore across the rename")


if __name__ == "__main__":
    main()
