"""Offline round trip with copied owner files, host verifier, simulated media and PF."""

import os
import shutil
import socket
import subprocess
import sys
import tempfile
from pathlib import Path

from assemble import (
    INSTALL,
    RESTORE,
    SELECTOR,
    check_views,
    checked_card,
    load_base,
    view,
)
from stage import (
    FULL,
    JP,
    REC,
    WIDE,
    A,
    D,
    F,
    K,
    P,
    V,
    W,
    digest,
    refresh,
    require,
    sha,
)

N = A / "native"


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
        if path == "/mnt/app/" + WIDE:
            src = D / "tree/mnt/app" / WIDE
        elif path.endswith("/start-ap.sh"):
            src = F / "eso/telephone/start-ap.sh"
        else:
            src = D / target.name
        require(digest(src) in allowed, path)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, target)
        sources[target] = src
    pf = unit / "mnt/app/armle/sbin/pfctl"
    pf.write_text(
        '#!/bin/sh\n[ "$#" = 4 ] && [ "$1" = -n ] && [ "$2" = -R ] && [ "$3" = -f ] && [ -s "$4" ]\n'
    )
    pf.chmod(0o755)
    return sources


def unpack(f, sd):
    for n, data in f.items():
        p = sd / n
        require(p.resolve().is_relative_to(sd.resolve()), "archive path")
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)


def host_variants(f, root):
    # Match upstream test_combined.prepare. Native checksums are exercised
    # by the same C source compiled for this host, only in the simulator.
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


def read(path):
    return {k: v[0] for k, v in checked_card(path).items()}


def verify(archive):
    base = {k: v[0] for k, v in load_base(archive).items()}
    card = read(P / "private/cards" / INSTALL)
    recovery = read(P / "private/cards" / RESTORE)
    f = view(card, JP)
    check_views(base, card, f, False)
    check_views(base, recovery, f, True)
    for files in (card, recovery):
        require(not {"pcm4-restore.txt", "pcm4-log.txt"}.intersection(files), "unexpected boot request")
    require(
        f[W + "wireless/dio_manager"] == f[FULL + "dio_manager"] == (D / "dio_manager").read_bytes(),
        "OEM USB",
    )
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
            require((p.returncode == 0) == ok, p.stdout[-1200:])
            return p.stdout

        def check(ok=True):
            return run(sd / SELECTOR, "check", ok=ok)

        def originals():
            require(
                all(p.read_bytes() == src.read_bytes() for p, src in sources.items()),
                "OEM files changed",
            )

        # Exercise the actual fallback branch using only stub stock services.
        mock = tmp / "boot"
        folder = mock / "mnt/app/root/pcm4-wireless"
        (folder / "wired").mkdir(parents=True)
        (folder / "boot.sh").write_bytes(f[W + "boot.sh"])
        persisted = mock / "mnt/persist/pcm4-wireless"
        persisted.mkdir(parents=True)
        (persisted / "trial.consumed").touch()
        (mock / "ramdisk/var/run").mkdir(parents=True)
        for service in ["btstack", "smartphone_integrator"]:
            stub = folder / "wired" / service
            stub.write_text('#!/bin/sh\necho "factory $1"\n')
            stub.chmod(0o700)
            out = subprocess.check_output(
                ["sh", folder / "boot.sh", service, "fixture"],
                env=dict(env, PCM4_WIRELESS_ROOT_PREFIX=str(mock)),
                text=True,
                timeout=30,
            )
            require(out.strip() == "factory fixture", "unconfirmed fallback")
        require(not (mock / "ramdisk/var/run/pcm4-wireless/active").exists(), "unexpected activation")

        manual = tmp / "manual"
        unpack(recovery, manual)
        require(
            "not supported" in run(manual / SELECTOR, "wireless", "carplay-install", ok=False),
            "manual card permits installation",
        )
        require("29 identity rows" in run(manual / SELECTOR, "check"), "manual selector")
        wide = unit / "mnt/app" / WIDE
        wide.write_bytes(b"mismatch")
        require("matches no firmware" in check(False), "foreign firmware")
        shutil.copyfile(sources[wide], wide)
        require(
            "not supported" in run(sd / SELECTOR, "wireless", "wlan-enable", ok=False),
            "unsupported action",
        )
        duplicate = sd / "pcm4-select/profiles/duplicate"
        duplicate.mkdir()
        shutil.copyfile(sd / JP / "identity.manifest", duplicate / "identity.manifest")
        require("matches 2 firmware" in check(False), "ambiguous profile")
        shutil.rmtree(duplicate)
        jar = JP + "files/" + FULL + "pcm4-cluster-addon.jar"
        (sd / jar).write_bytes(b"invalid")
        require("damaged" in check(False), "corrupt overlay")
        (sd / jar).write_bytes(card[jar])
        (sd / "pcm4-restore.txt").touch()
        require(
            "conflicting restore" in run(sd / SELECTOR, "wireless", "carplay-install", ok=False),
            "restore request",
        )
        (sd / "pcm4-restore.txt").unlink()
        require("29 identity rows" in check(), "JP profile selection")
        require(all((sd / n).read_bytes() == v for n, v in f.items()), "wrong overlay")
        originals()
        print(
            "PASS profiles, ambiguous and unknown firmware, JP action guard, damaged overlay",
            flush=True,
        )

        def host(files, slot):
            unpack(host_variants(files, tmp), slot)
            for n in (
                K + "integration/pcm4-verify",
                FULL + "pcm4-verify",
                REC + K + "integration/pcm4-verify",
            ):
                (slot / n).chmod(0o755)

        host(f, sd)
        block = sd / K / "backups"
        block.write_bytes(b"unavailable")
        require(
            "SD recovery backup failed" in run(sd / W / "carplay.sh", "install", ok=False),
            "backup gate",
        )
        originals()
        block.unlink()
        out = run(sd / W / "carplay.sh", "install")
        require(
            "DONE: JP trial staged" in out and "Verified CarPlay recovery backup" in out, "trial stage"
        )
        print("PASS mandatory backup and JP trial", flush=True)
        project = unit / "mnt/app/root"
        state = unit / "mnt/persist/pcm4-wireless"
        ram = unit / "ramdisk/var/run/pcm4-wireless"
        record = unit / "mnt/persist/pcm4-carplay/installed"
        require(not (state / "jp-wireless-map").exists(), "unexpected wireless map")
        require(
            "package=trial" in record.read_text() and not (state / "enabled").exists(),
            "no pre-approval",
        )
        (state / "trial.pending").rename(state / "trial.consumed")
        ram.mkdir(exist_ok=True)
        (ram / "active").touch()
        runtime = (project / W / "runtime.sh").read_text()
        require("jp_confirm || :" in runtime, "observer")
        observer = runtime[runtime.index("# JP trial.") : runtime.index("# Start once in the existing runtime")]
        restart = runtime[
            runtime.index("jp17_policy()") : runtime.index("jp19_safe()")
        ]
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
        # Real local AF_UNIX inode. No listener, network, phone or target binaries.
        sd.rename(tmp / "ejected")
        with socket.socket(socket.AF_UNIX) as local:
            cwd = Path.cwd()
            try:
                os.chdir(unit / "tmp")
                local.bind("carplay_si_control.sock")
            finally:
                os.chdir(cwd)
            out = run(probe)
            require(
                "PASS automatic save without SD" in out and "package=full" in record.read_text(),
                "confirmation",
            )
        (tmp / "ejected").rename(sd)
        for name in ("runtime.pid", "session.media", "active"):
            (ram / name).unlink()
        require(
            "Wireless CarPlay: installed" in run(sd / W / "carplay.sh", "status"), "reboot preference"
        )
        run(sd / W / "carplay.sh", "install", ok=False)
        require((state / "enabled").is_file(), "repeat install")
        host(view(recovery, JP), manual)
        run(manual / W / "carplay.sh", "restore")
        require(not state.exists() and not record.exists() and not (project / W).exists(), "uninstall")
        originals()
        print("PASS media confirmation, no SD, repeat install rejection, recovery and byte comparison")


if __name__ == "__main__":
    verify(Path(sys.argv[1]))
