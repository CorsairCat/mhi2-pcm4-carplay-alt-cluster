#!/usr/bin/env python3
"""0.6.13 host test: boot.sh skips the firmware hash when every size and the
manifest match the last full check that held, and hashes again otherwise.

Runs the real boot.sh and identity-check.sh against a fixture unit root
(PCM4_WIRELESS_ROOT_PREFIX; identity-check.sh then uses shasum)."""
import hashlib
import os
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

        # Wireless off: no identity work at all.
        (lsd / "lsd.jxe").rmdir()
        (state / "enabled").unlink()
        out, log_text = subprocess.run(["true"]), None
        shutil.rmtree(ram, ignore_errors=True)
        result = subprocess.run(["sh", str(root / "boot.sh"), "btstack"], env=env, text=True,
                                capture_output=True, timeout=30)
        assert result.stdout.strip() == "wired BT", result
    print("PASS identity fast path: full check saves sizes, unchanged sizes skip the hash, "
          "size/manifest/development switch rehash, mismatch drops the cache and stays wired")


if __name__ == "__main__":
    main()
