#!/usr/bin/env python3
"""Run the full card's boot and installer against a disposable PF model."""
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from zipfile import ZipFile


PROFILE = """scrub in all
block drop in quick on uap0 from <blacklist> to any
block drop in quick on uap0 inet from ! (uap0:network) to any
block drop in quick on uap0 from any to (uap0)
anchor "wlan_data" in on uap0 from (uap0:network) to any
"""
STUB_PF = r"""#!/usr/bin/env python3
import os
from pathlib import Path
import sys

base = Path(os.environ["TEST_PF"])
args = sys.argv[1:]
rules = base / ("anchor" if "-a" in args else "root")
if "-sr" in args:
    if os.environ.get("TEST_HOLD_PF") == rules.name:
        import time
        time.sleep(30)
    if (rules.name == "anchor" and (base / "fail-readback").exists()
            and rules.read_text()):
        sys.exit(1)
    sys.stdout.write(rules.read_text())
    delayed = base / "startup-root"
    if rules.name == "root" and delayed.exists():
        rules.write_text(delayed.read_text())
        delayed.unlink()
    if rules.name == "root" and os.environ.get("TEST_CHANGE_PF") == "1":
        sys.stdout.write("block in quick on ecm0 all\n")
elif "-R" in args:
    proposed = Path(args[args.index("-f") + 1]).read_text()
    if "-n" in args:
        if (base / "reject-saved-parse").exists() and Path(args[-1]).name == "check.conf":
            sys.exit(1)
    else:
        if (base / "forbid-live-writes").exists():
            (base / "unexpected-live-write").touch()
            sys.exit(1)
        if rules.name == "root" and os.environ.get("TEST_ROOT_COMMIT"):
            attempts = base / "root-commits"
            with attempts.open("a") as log:
                log.write("commit\n")
            scenario = os.environ["TEST_ROOT_COMMIT"]
            if scenario == "busy-once" and len(attempts.read_text().splitlines()) == 1:
                rules.write_text(rules.read_text() + "block in quick on ppp0 all\n")
                print("pfctl: DIOCXCOMMIT: Resource busy", file=sys.stderr)
                sys.exit(1)
            if scenario == "busy-always":
                print("pfctl: DIOCXCOMMIT: Resource busy", file=sys.stderr)
                sys.exit(1)
            if scenario == "unrelated":
                print("pfctl: DIOCXCOMMIT: Permission denied", file=sys.stderr)
                sys.exit(1)
        rules.write_text(proposed)
else:
    sys.exit(2)
"""


def exercise(archive_path, stock, folder):
    unit = folder / "unit"
    sd = folder / "sd"
    app = unit / "mnt/app"
    root = app / "root/pcm4-wireless"
    apps = app / "eso/bin/apps"
    state = unit / "mnt/persist/pcm4-wireless"
    ram = unit / "ramdisk/var/run/pcm4-wireless"
    sock_path = unit / "tmp/carplay_si_control.sock"
    pf = app / "armle/sbin/pfctl"
    model = folder / "pf"
    for directory in (apps, app / "root", app / "eso/lib", ram.parent, sock_path.parent, pf.parent, model):
        directory.mkdir(parents=True)

    def stub(path, script):
        path.write_text(script)
        path.chmod(0o755)

    stub(pf, STUB_PF)
    original_profile = model / "root"
    owned_rules = model / "anchor"
    original_profile.write_text(PROFILE)
    owned_rules.touch()
    for directory, names in ((apps, ("smartphone_integrator", "btstack", "dio_manager")),
                             (app / "eso/lib", ("libairplay.so",))):
        for name in names:
            shutil.copyfile(stock / name, directory / name)
            (directory / name).chmod(0o755)
    with ZipFile(archive_path) as archive:
        archive.extractall(sd)
    card = sd / "pcm4-wireless"
    hybrid = (card / "cn-firewall-saved.sh").exists()
    cn_identity = "CN CarPlay fallback accessory identity verified." in (card / "runtime.sh").read_text()
    profiles = {}
    etc = unit / "mnt/system/etc"
    saved_rules = etc / "pcm4-carplay-pf.conf"
    saved_backup = state.parent / "pcm4-cn-pf-originals"
    if hybrid:
        etc.mkdir(parents=True)
        for profile in (card / "saved-pf/stock").iterdir():
            profiles[profile.name] = profile.read_bytes()
            (etc / profile.name).write_bytes(profiles[profile.name])

    def assert_stock_profiles():
        assert not saved_rules.exists()
        assert all((etc / name).read_bytes() == data for name, data in profiles.items())

    env = dict(os.environ, PCM4_WIRELESS_ROOT_PREFIX=str(unit), TEST_PF=str(model))

    def run(path, *args, code=0, extra_env=None):
        result = subprocess.run(["sh", str(path), *args], env=dict(env, **(extra_env or {})),
                                capture_output=True, text=True, timeout=18)
        assert result.returncode == code, (path, args, result)
        return result

    def manage(name, code=0):
        return run(card / "manage.sh", name, code=code)

    def restart():
        shutil.rmtree(ram)
        original_profile.write_text(PROFILE)
        owned_rules.write_text("")

    manage("test")
    if hybrid:
        assert_stock_profiles()
        assert not saved_backup.exists()
    boot = root / "boot.sh"
    bt_candidate = root / "wireless/btstack"
    saved_bt = root / "wired/btstack"
    real_candidate, real_bt = bt_candidate.read_bytes(), saved_bt.read_bytes()
    stub(bt_candidate, "#!/bin/sh\necho candidate\n")
    stub(saved_bt, "#!/bin/sh\necho wired\n")
    original_profile.write_text("scrub in all\n")
    assert run(boot, "btstack").stdout.strip() == "wired"
    assert not (ram / "active").exists() and not owned_rules.read_text()
    assert "Retrying" not in (ram / "runtime.log").read_text()
    restart()
    assert run(boot, "btstack").stdout.strip() == "wired"
    restart()
    (state / "trial.pending").touch()
    original_profile.write_text("")
    (model / "forbid-live-writes").touch()
    assert run(boot, "btstack").stdout.strip() == "wired"
    assert "root readback empty after 3 attempts" in (ram / "runtime.log").read_text()
    assert "boot stdout length=0" in (ram / "runtime.log").read_text()
    original_profile.write_text(PROFILE)
    run(card / "collect-evidence.sh")
    evidence, = (sd / "pcm4-tests/logs").glob("wireless-evidence-*")
    assert (evidence / "filter.wired").read_bytes() == b""
    assert (evidence / "filter.gem").read_text() == PROFILE
    assert "expected stock safeguards" in (evidence / "firewall-gem.txt").read_text()
    shutil.rmtree(evidence)
    restart()
    (ram / "filter.wired").mkdir(parents=True)
    failure = run(root / "cn-firewall.sh", "prepare", code=1)
    assert f"boot stdout length={len(PROFILE)}" in failure.stdout
    assert "could not save the boot readback" in failure.stderr
    assert not (model / "unexpected-live-write").exists()
    (model / "forbid-live-writes").unlink()
    commits = model / "root-commits"
    if not hybrid:
        (state / "enabled").touch()
    for scenario, count in (("busy-always", 3), ("unrelated", 1)):
        restart()
        if hybrid:
            (state / "trial.pending").touch()
        commits.write_text("")
        result = run(boot, "btstack", extra_env={"TEST_ROOT_COMMIT": scenario})
        assert result.stdout.strip() == "wired"
        assert len(commits.read_text().splitlines()) == count
        assert not (ram / "active").exists() and not owned_rules.read_text()
        assert original_profile.read_text() == PROFILE
        assert (state / ("trial.consumed" if hybrid else "enabled")).exists()
    if not hybrid:
        (state / "enabled").unlink()
    for path, binary in ((bt_candidate, real_candidate), (saved_bt, real_bt)):
        path.write_bytes(binary)
    manage("test")
    restart()
    stub(bt_candidate, "#!/bin/sh\necho candidate\n")
    commits.write_text("")
    original_profile.write_text("")
    (model / "startup-root").write_text(PROFILE)
    result = run(boot, "btstack", extra_env={"TEST_ROOT_COMMIT": "busy-once"})
    assert result.stdout.strip() == "candidate"
    assert len(commits.read_text().splitlines()) == 2
    assert "root readback empty on attempt 1" in (ram / "runtime.log").read_text()
    assert "Retrying with fresh readback" in (ram / "runtime.log").read_text()
    bt_candidate.write_bytes(real_candidate)
    assert not owned_rules.read_text()
    boot_profile = PROFILE + "block in quick on ppp0 all\n"
    assert original_profile.read_text().replace(
        'anchor "PCM4WirelessCarPlay" in on uap0 inet from (uap0:network) to any\n', ""
    ) == boot_profile

    firewall = root / "cn-firewall.sh"
    conf = folder / "config"
    conf.mkdir()
    (conf / "framework.json").touch()
    (conf / "dio_manager.json").touch()
    replacements = {}
    for name, script in {
        "wireless_autoconf": '#!/bin/sh\n: > "$2"\n',
        "wireless-daemon": """#!/bin/sh
set -eu
[ "$1" = --check-config ]
echo "$IPL_CONFIG_DIR_DIO_MANAGER" >> "$TEST_PF/identity-checks"
case "${TEST_IDENTITY:-factory}" in
    factory) [ "$IPL_CONFIG_DIR_DIO_MANAGER" = "$IPL_CONFIG_DIR" ] ;;
    unrelated) echo 'invalid CP_CHANNEL' >&2; exit 78 ;;
    *)
        if [ "$IPL_CONFIG_DIR_DIO_MANAGER" = "$IPL_CONFIG_DIR" ]; then
            echo 'missing/string required: iap2.accessoryIdentification.displayName' >&2
            exit 78
        fi
        [ "${TEST_IDENTITY}" = missing ] || exit 78
        [ -r "$IPL_CONFIG_DIR_DIO_MANAGER/dio_manager.json" ]
        ;;
esac
""",
        "wireless_runtime": """#!/bin/sh
echo "$IPL_CONFIG_DIR_DIO_MANAGER" > "$TEST_PF/runtime-started"
exec sleep 180
""",
    }.items():
        target = root / name
        replacements[target] = target.read_bytes()
        stub(target, script)
    runtime_env = {"IPL_CONFIG_DIR": str(conf), "IPL_CONFIG_DIR_DIO_MANAGER": str(conf)}
    identity_checks = model / "identity-checks"
    for identity, count in (("unrelated", 1), ("fallback-rejected", 2 if cn_identity else 1)):
        identity_checks.write_text("")
        run(root / "runtime.sh", code=78, extra_env=dict(runtime_env, TEST_IDENTITY=identity))
        checks = identity_checks.read_text().splitlines()
        assert checks[0] == str(conf) and len(checks) == count
        assert not list(ram.glob("dio-config.*"))
        assert not (ram / "filter.open").exists() and not (model / "runtime-started").exists()

    identity_checks.write_text("")
    prepared_root = original_profile.read_text()
    for unsafe_root in ("", prepared_root.replace("to any\n", "to any extra\n", 1),
                        prepared_root.replace("in on uap0 inet from (uap0:network) to any", "in all", 1),
                        prepared_root + "block in quick on ecm0 all\n"):
        original_profile.write_text(unsafe_root)
        run(root / "runtime.sh", code=1, extra_env=runtime_env)
        assert original_profile.read_text() == unsafe_root
        assert not owned_rules.read_text() and not (ram / "filter.applied").exists()
        assert not (model / "runtime-started").exists()
    assert set(identity_checks.read_text().splitlines()) == {str(conf)}

    # Model the on-car WLAN root replacement after prepare.
    live_profile = PROFILE + "block in quick on ecm0 all\n"
    original_profile.write_text(live_profile)
    failure = model / "fail-readback"
    failure.touch()
    open_failure = run(root / "runtime.sh", code=1, extra_env=runtime_env)
    assert "anchor reattached and verified" in open_failure.stdout
    assert "anchor-readback failed (exit=1)" in open_failure.stderr
    assert (ram / "filter.before").read_text() == boot_profile
    assert (ram / "filter.open").read_text() == live_profile
    assert (ram / "filter.wired").read_text() == live_profile
    assert original_profile.read_text().replace(
        'anchor "PCM4WirelessCarPlay" in on uap0 inet from (uap0:network) to any\n', ""
    ) == live_profile
    assert not owned_rules.read_text()
    assert not (ram / "filter.applied").exists() and not (ram / "runtime.pid").exists()
    failure.unlink()

    # Exercise reattachment on the successful runtime path too.
    original_profile.write_text(live_profile)
    identity_checks.write_text("")
    runtime_with_identity = dict(env, **runtime_env, TEST_IDENTITY="missing" if cn_identity else "factory")
    with subprocess.Popen(["sh", str(root / "runtime.sh")], env=runtime_with_identity) as runtime:
        try:
            for _ in range(100):
                if (ram / "filter.applied").is_file():
                    break
                time.sleep(.04)
            run(firewall, "check")
            for _ in range(100):
                if (model / "runtime-started").exists():
                    break
                time.sleep(.04)
            config_dir = Path((model / "runtime-started").read_text().strip())
            if cn_identity:
                assert config_dir.parent == ram
                assert identity_checks.read_text().splitlines() == [str(conf), str(config_dir)]
                generated = json.loads((config_dir / "dio_manager.json").read_text())
                assert generated["iap2"]["accessoryIdentification"] == {
                    "displayName": "Porsche PCM4",
                    "manufacturer": "Porsche",
                    "firmwareVersion": "MHI2_CN_POG11_K0816",
                }
            else:
                assert config_dir == conf
                assert identity_checks.read_text().splitlines() == [str(conf)]
            assert (conf / "dio_manager.json").read_text() == ""
            if (card / "collect-evidence.sh").exists():
                run(card / "collect-evidence.sh")
                snapshot, = (sd / "pcm4-tests/logs").glob("wireless-evidence-*")
                assert (snapshot / "filter.before").read_text() == boot_profile
                assert (snapshot / "filter.open").read_text() == live_profile
                assert (snapshot / "filter.applied").stat().st_size
            for target, binary in replacements.items():
                target.write_bytes(binary)
            with socket.socket(socket.AF_UNIX) as listener:
                listener.bind(str(sock_path))
                assert "complete a session" in manage("install", code=1).stderr
                (ram / "session.verified").write_text("1\n")
                bounded = (card / "promotion-check.sh").exists()
                expected_failure = "Firewall verification failed" if bounded else "complete a session"
                failure = run(card / "manage.sh", "install", code=1,
                              extra_env={"TEST_CHANGE_PF": "1"})
                assert expected_failure in failure.stderr, failure
                if bounded:
                    for rules in ("root", "anchor"):
                        failure = run(card / "manage.sh", "install", code=1,
                                      extra_env={"TEST_HOLD_PF": rules})
                        assert f"PF {rules} readback timed out" in failure.stderr, failure
                        assert not (state / "enabled").exists()
                        assert not list(ram.glob("install-readback.*"))
                if hybrid:
                    assert_stock_profiles()
                    rejected = model / "reject-saved-parse"
                    rejected.touch()
                    failure = manage("install", code=1)
                    assert "Could not save" in failure.stderr and "firewall profiles" in failure.stderr
                    assert "Factory firewall profiles restored" in failure.stderr
                    assert not (state / "enabled").exists()
                    assert_stock_profiles()
                    rejected.unlink()
                manage("install")
            assert (state / "enabled").is_file()
            if hybrid:
                assert not (ram / "firewall.saved").exists()
                assert all((saved_backup / name).read_bytes() == data for name, data in profiles.items())
                assert all((etc / name).read_bytes() == (card / "saved-pf/modified" / name).read_bytes()
                           for name in profiles)
                assert saved_rules.read_bytes() == (card / "cn-firewall.rules").read_bytes()
                run(firewall, "check")
                runtime.terminate()
                assert runtime.wait(timeout=8) == 1

                # The OEM reloads the saved rules on the next boot. Initially
                # model the root arriving after the first read-only preflight.
                restart()
                (model / "startup-root").write_text(PROFILE.replace(
                    "block drop in quick on uap0 from any to (uap0)\n",
                    'anchor "PCM4WirelessCarPlay" in on uap0 inet from (uap0:network) to any\n'
                    "block drop in quick on uap0 from any to (uap0)\n",
                ))
                owned_rules.write_bytes(saved_rules.read_bytes())
                (model / "forbid-live-writes").touch()
                stub(bt_candidate, "#!/bin/sh\necho saved-candidate\n")
                assert run(boot, "btstack").stdout.strip() == "saved-candidate"
                bt_candidate.write_bytes(real_candidate)
                assert (ram / "firewall.saved").is_file()
                assert "Retrying readback" in (ram / "runtime.log").read_text()
                run(firewall, "open")
                run(firewall, "check")
                # Model an interrupted restore with one missing local backup.
                (etc / "pf.ppp0.conf").write_bytes(profiles["pf.ppp0.conf"])
                (saved_backup / "pf.conf").unlink()

            # Neither unrelated wireless SD content nor a later DIO revision
            # should interfere with restoring the two verified originals.
            (card / "cn-firewall.rules").write_text("damaged SD file")
            (apps / "dio_manager").write_text("later wired DIO")
            (apps / "btstack.pcm4-wireless-new").write_text("interrupted swap")
            manage("reset")
            if hybrid:
                assert_stock_profiles()
                assert not (model / "unexpected-live-write").exists()
                restart()
            else:
                assert runtime.wait(timeout=8) == 0
        finally:
            if runtime.poll() is None:
                runtime.terminate()
                runtime.wait(timeout=8)
    assert not owned_rules.read_text()
    assert not list(ram.glob("dio-config.*"))
    assert not (ram / "filter.applied").exists()
    assert not root.exists() and not state.exists()
    assert (apps / "dio_manager").read_text() == "later wired DIO"
    for service in ("btstack", "smartphone_integrator"):
        assert (apps / service).read_bytes() == (stock / service).read_bytes()
    print("PASS: PF busy recovery and wired fallback, identity, reattachment, evidence, promotion and reset")
    if hybrid:
        print("PASS: temporary trial, rejected Install rollback, saved promotion, read-only reboot and exact profile restore")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="cp-pf-", dir="/tmp") as temp:
        exercise(Path(sys.argv[1]), Path(sys.argv[2]), Path(temp))
