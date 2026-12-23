#!/usr/bin/env python3
"""0.6.13 host test: boot.sh skips the firmware hash when every size and the
manifest match the last full check that held, and hashes again otherwise.

Runs the real boot.sh and identity-check.sh against a fixture unit root
(PCM4_WIRELESS_ROOT_PREFIX; identity-check.sh then uses shasum)."""
import hashlib
import os
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent


def sha(data):
    return hashlib.sha256(data).hexdigest()


def main():
    with tempfile.TemporaryDirectory() as tmp:
        unit = Path(tmp) / "unit"
        root = unit / "mnt/app/root/pcm4-wireless"
        state = unit / "mnt/persist/pcm4-wireless"
        lsd = unit / "mnt/app/eso/hmi/lsd"
        for path in (root / "wired", root / "wireless", state, lsd, unit / "ramdisk/var/run",
                     unit / "eso/lib", unit / "ifs"):
            path.mkdir(parents=True)
        (state / "enabled").touch()
        shutil.copy(HERE / "boot.sh", root / "boot.sh")
        shutil.copy(HERE / "identity-check.sh", root / "identity-check.sh")
        for name, body in (("runtime.sh", ":\n"), ("si_startup", 'echo "wireless SI"\n'),
                           ("wireless/btstack", 'echo "wireless BT"\n'), ("wired/btstack", 'echo "wired BT"\n'),
                           ("wired/smartphone_integrator", 'echo "wired SI"\n'),
                           ("wireless/smartphone_integrator", ":\n")):
            (root / name).write_text("#!/bin/sh\n" + body)
            (root / name).chmod(0o755)
        lib = unit / "eso/lib/libutil.so"
        jxe = unit / "ifs/lsd.jxe"
        lib.write_bytes(b"library-1")
        jxe.write_bytes(b"jxe-1")
        manifest = root / "identity.manifest"

        def write_manifest(extra=""):
            manifest.write_text(f"# fixture\nneed /eso/lib/libutil.so {sha(lib.read_bytes())}{extra}\n"
                                f"hmi /ifs/lsd.jxe {sha(jxe.read_bytes())}\n")

        write_manifest()
        env = dict(os.environ, PCM4_WIRELESS_ROOT_PREFIX=str(unit))
        ram = unit / "ramdisk/var/run/pcm4-wireless"

        def boot():
            shutil.rmtree(ram, ignore_errors=True)
            shutil.rmtree(unit / "ramdisk/var/run/pcm4-bootcard", ignore_errors=True)
            result = subprocess.run(["sh", str(root / "boot.sh"), "btstack"], env=env, text=True,
                                    capture_output=True, timeout=30)
            assert result.returncode == 0, result
            log = (ram / "runtime.log").read_text()
            return result.stdout.strip(), log

        saved = state / "identity.sizes"
        out, log = boot()
        assert out == "wireless BT" and "all firmware files match" in log and "hash skipped" not in log, (out, log)
        assert saved.is_file(), "sizes not saved after a full check that held"
        text = saved.read_text()
        assert "libutil.so" in text and "need /eso/lib/libutil.so" in text, text
        assert (ram / "started.btstack").is_dir(), "0.6.13 start marker"

        out, log = boot()
        assert out == "wireless BT" and "hash skipped" in log and "all firmware files match" not in log, (out, log)

        # A firmware change of any size: full check, mismatch, wired, cache dropped.
        lib.write_bytes(b"library-22")
        out, log = boot()
        assert out == "wired BT" and "firmware files differ" in log and not saved.exists(), (out, log)
        out, log = boot()
        assert out == "wired BT" and "hash skipped" not in log, (out, log)

        # Back to the profile's file: hashed again, holds, saved again.
        lib.write_bytes(b"library-1")
        out, log = boot()
        assert out == "wireless BT" and "all firmware files match" in log and saved.is_file(), (out, log)

        # A new card (different manifest): hashed again even with the same sizes.
        write_manifest("," + sha(b"another"))
        out, log = boot()
        assert out == "wireless BT" and "all firmware files match" in log and "hash skipped" not in log, (out, log)
        out, log = boot()
        assert "hash skipped" in log, log

        # development_activated switches the hmi row to lsd/lsd.jxe: hashed again.
        (lsd / "lsd.jxe").write_bytes(b"jxe-1")
        (lsd / "development_activated").touch()
        out, log = boot()
        assert out == "wireless BT" and "all firmware files match" in log and "hash skipped" not in log, (out, log)

        # A size that cannot be read: never trusted, full check.
        (lsd / "lsd.jxe").unlink()
        (lsd / "lsd.jxe").mkdir()
        out, log = boot()
        assert "hash skipped" not in log, log

        (lsd / "lsd.jxe").rmdir()
        (lsd / "development_activated").unlink()

        # 0.6.17: the installer records the identity, so the first boot skips the hash.
        manage = (HERE / "manage.sh").read_text()
        record = re.search(r"^record_identity\(\) \{\n.*?^\}\n", manage, re.S | re.M).group(0)
        select = (HERE / "region-select.sh").read_text()
        handoff = re.search(r"^passed=\$ident_prefix/tmp/pcm4-identity\.passed\n.*?^fi\n", select,
                            re.S | re.M).group(0)
        (unit / "tmp").mkdir(exist_ok=True)
        passed = unit / "tmp/pcm4-identity.passed"

        card = Path(tmp) / "sd/pcm4-wireless"
        card.mkdir(parents=True)
        card_log = Path(tmp) / "sd/pcm4ac-kit/logs/identity-install.txt"
        run_dir = unit / "ramdisk/var/run"

        def install():
            card_log.unlink(missing_ok=True)
            script = (f"set -eu\nprefix={unit}\nroot={root}\nstate={state}\ncard={card}\n"
                      f"run={run_dir}\nverify=/nonexistent\n{record}record_identity || :\n")
            out = subprocess.run(["sh", "-c", script], text=True, capture_output=True, check=True).stdout
            leftovers = [p.name for p in run_dir.glob(".pcm4-identity*")] + \
                [p.name for p in state.glob("identity.digests*")]
            assert not leftovers, leftovers
            return out

        def select_run():
            profiles = Path(tmp) / "profiles"
            (profiles / "m").mkdir(parents=True, exist_ok=True)
            shutil.copy(manifest, profiles / "m/identity.manifest")
            script = (f"set -eu\nident_prefix={unit}\nprofiles={profiles}\nmatched=m\n"
                      f". {root}/identity-check.sh\n{handoff}")
            subprocess.run(["sh", "-c", script], check=True)

        # Region card: no record from select; the installer checks every file itself.
        saved.unlink(missing_ok=True)
        out = install()
        assert "Firmware identity holds; recorded for the first boot." in out and saved.is_file(), out
        rows = card_log.read_text()
        assert "match need /eso/lib/libutil.so" in rows and "MISMATCH" not in rows, rows
        out, log = boot()
        assert out == "wireless BT" and "hash skipped" in log and "all firmware files match" not in log, (out, log)

        # Universal card: select checked every file on this boot; the installer only compares sizes.
        saved.unlink()
        select_run()
        assert passed.is_file() and "need /eso/lib/libutil.so" in passed.read_text()
        out = install()
        assert "checked by this card on this boot" in out and saved.is_file(), out
        assert not card_log.exists(), "select route: select.sh already reports on the card"
        out, log = boot()
        assert "hash skipped" in log, log

        # A stale or foreign select record is not trusted: full check.
        saved.unlink()
        passed.write_text("stale\n")
        out = install()
        assert "Firmware identity holds" in out and "checked by this card" not in out, out

        # Firmware differs at install: nothing recorded, the first boot checks and stays wired.
        saved.unlink()
        passed.unlink()
        lib.write_bytes(b"library-333")
        out = install()
        assert "WARNING: firmware files differ" in out and not saved.exists(), out
        assert "MISMATCH need /eso/lib/libutil.so" in card_log.read_text(), card_log.read_text()
        out, log = boot()
        assert out == "wired BT" and "firmware files differ" in log, (out, log)
        lib.write_bytes(b"library-1")

        # 0.7.5: Install on a live system sees mm-ipod through the r5 per-boot
        # link (our launcher). The record carries the RAM stock copy's size
        # under the row's path, so the first boot (no link yet) skips the hash.
        sbin = unit / "mnt/app/armle/usr/sbin"
        sbin.mkdir(parents=True)
        mm = sbin / "mm-ipod"
        stock_mm = b"stock mm-ipod binary, longer than the launcher" * 3
        mm.write_bytes(stock_mm)
        launcher = root / "pcm4-mm-ipod"
        launcher.write_bytes(b"#!launcher\n")
        iap2_ram = unit / "ramdisk/var/run/pcm4-iap2"
        iap2_ram.mkdir(parents=True, exist_ok=True)
        stock_copy = iap2_ram / "mm-ipod.stock"
        write_manifest(f"\nipod /mnt/app/armle/usr/sbin/mm-ipod {sha(stock_mm)}")

        def link_launcher():
            stock_copy.write_bytes(stock_mm)
            mm.unlink()
            mm.symlink_to(launcher)

        def unlink_launcher(copy=True):
            mm.unlink()
            mm.write_bytes(stock_mm)
            stock_copy.unlink(missing_ok=True)

        # Region card: installer check with the link active.
        saved.unlink(missing_ok=True)
        passed.unlink(missing_ok=True)
        link_launcher()
        out = install()
        assert "Firmware identity holds; recorded for the first boot." in out and saved.is_file(), out
        assert f"{len(stock_mm)} {mm}" in saved.read_text(), saved.read_text()
        assert "match ipod /mnt/app/armle/usr/sbin/mm-ipod" in card_log.read_text(), card_log.read_text()
        unlink_launcher()
        out, log = boot()
        assert out == "wireless BT" and "hash skipped" in log and "all firmware files match" not in log, (out, log)

        # Universal card: select's record taken with the link active is the same.
        saved.unlink()
        link_launcher()
        select_run()
        assert f"{len(stock_mm)} {mm}" in passed.read_text(), passed.read_text()
        out = install()
        assert "checked by this card on this boot" in out and saved.is_file(), out
        unlink_launcher()
        out, log = boot()
        assert out == "wireless BT" and "hash skipped" in log, (out, log)

        # Linked with no stock copy: no record, the first boot checks every file.
        saved.unlink()
        passed.unlink()
        link_launcher()
        stock_copy.unlink()
        out = install()
        assert "sizes could not be read" in out and not saved.exists(), out
        unlink_launcher()
        out, log = boot()
        assert out == "wireless BT" and "all firmware files match" in log and "hash skipped" not in log, (out, log)

        # Recorded with the link, then mm-ipod changes: full check, wired.
        saved.unlink()
        link_launcher()
        out = install()
        assert saved.is_file(), out
        unlink_launcher()
        mm.write_bytes(stock_mm + b"x")
        out, log = boot()
        assert out == "wired BT" and "firmware files differ" in log and "hash skipped" not in log, (out, log)
        mm.write_bytes(stock_mm)
        out, log = boot()
        assert out == "wireless BT" and "all firmware files match" in log, (out, log)

        # Not linked at install (stock file in place): stock size as before.
        saved.unlink()
        out = install()
        assert f"{len(stock_mm)} {mm}" in saved.read_text(), out
        out, log = boot()
        assert "hash skipped" in log, log

        # Wireless off: no identity work at all.
        (state / "enabled").unlink()
        out, log_text = subprocess.run(["true"]), None
        shutil.rmtree(ram, ignore_errors=True)
        result = subprocess.run(["sh", str(root / "boot.sh"), "btstack"], env=env, text=True,
                                capture_output=True, timeout=30)
        assert result.stdout.strip() == "wired BT", result
    print("PASS identity fast path: full check saves sizes, unchanged sizes skip the hash, "
          "size/manifest/development switch rehash, mismatch drops the cache and stays wired; "
          "0.6.17 install record (select or installer check) skips the first-boot hash, "
          "stale record rechecked, mismatch at install records nothing; "
          "0.7.5 mm-ipod launcher link at install records the stock copy size (no copy: no record)")


if __name__ == "__main__":
    main()
