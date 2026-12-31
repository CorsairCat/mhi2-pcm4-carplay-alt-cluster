#!/usr/bin/env python3
"""Host regression tests for wireless_runtime.c mDNS IPC-lost recovery.

Verifies the PCM4 si_mode fix when a wired session's own mdnsd unlinks
/var/run/mdnsd/mdnsd on exit while wireless_runtime's owned mdnsd child
is still alive (protected by libpcm4-mdns-guard.so):
  1. In si_mode, wireless_runtime stops the stale owned mdnsd and restarts
     a fresh mdnsd without killing or restarting wireless-daemon.
  2. In non-si_mode (legacy supervisor mode), the existing fail-closed
     behaviour (exit=1) is preserved.
"""
import os
import pathlib
import subprocess
import sys
import tempfile
import time

HERE = pathlib.Path(__file__).resolve().parent
SRC = HERE.parent / "gpl-source/hook/wireless/integration/wireless_runtime.c"


def compile_runtime(out_bin):
    subprocess.run(
        ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", str(SRC), "-o", str(out_bin)],
        check=True,
    )


def run_ipc_loss_case(rt_bin, si_mode):
    with tempfile.TemporaryDirectory() as td:
        p = pathlib.Path(td)
        run_dir = p / "mdns_run"
        run_dir.mkdir()
        ipc_flag = p / "ipc_ok"
        mdns_starts = p / "mdns_starts"
        daemon_starts = p / "daemon_starts"

        probe = p / "mdns_probe"
        probe.write_text(f'#!/bin/sh\n[ -f "{ipc_flag}" ] && exit 0\nexit 2\n')
        probe.chmod(0o755)

        mdns = p / "fake_mdnsd"
        mdns.write_text(
            f'#!/bin/sh\necho $$ >> "{mdns_starts}"\n: > "{ipc_flag}"\n'
            f'trap \'rm -f "{ipc_flag}"; exit 0\' TERM\n'
            f'while :; do sleep 1; done\n'
        )
        mdns.chmod(0o755)

        daemon = p / "fake_daemon"
        daemon.write_text(
            f'#!/bin/sh\necho $$ >> "{daemon_starts}"\n'
            f'trap \'exit 0\' TERM\n'
            f'while :; do sleep 1; done\n'
        )
        daemon.chmod(0o755)

        env = dict(
            os.environ,
            CP_MDNS_PROBE=str(probe),
            CP_MDNS_BINARY=str(mdns),
            CP_MDNS_RUN_DIR=str(run_dir),
            CP_MDNS_MARKER=str(p / "marker"),
            CP_MDNS_LOCK=str(p / "rt.lock"),
            CP_MDNS_HEALTH_MS="300",
            CP_MDNS_READY_MS="3000",
            CARPLAY_DIO_OWNER_LOCK=str(p / "owner.lock"),
            CARPLAY_DIO_WIRED_PRIORITY_LOCK=str(p / "wired.lock"),
        )
        if si_mode:
            env["CP_SI_CONTROL"] = "/tmp/fake_si.sock"
        else:
            env.pop("CP_SI_CONTROL", None)

        proc = subprocess.Popen(
            [str(rt_bin), str(daemon)], env=env, stderr=subprocess.PIPE, text=True
        )
        try:
            for _ in range(40):
                if daemon_starts.exists() and mdns_starts.exists():
                    break
                time.sleep(0.1)
            assert len(mdns_starts.read_text().splitlines()) == 1
            assert len(daemon_starts.read_text().splitlines()) == 1

            # Simulate wired mdnsd unlinking /var/run/mdnsd/mdnsd while owned mdnsd is still alive.
            ipc_flag.unlink()

            if si_mode:
                recovered = False
                for _ in range(50):
                    if len(mdns_starts.read_text().splitlines()) >= 2 and ipc_flag.exists():
                        recovered = True
                        break
                    time.sleep(0.1)
                assert recovered, "si_mode wireless_runtime did not recover mdnsd after IPC loss"
                assert proc.poll() is None, "si_mode wireless_runtime exited instead of recovering"
                assert len(daemon_starts.read_text().splitlines()) == 1, "daemon must stay alive"
                proc.terminate()
                _, err = proc.communicate(timeout=5)
                assert "lost IPC; stopping stale child and restarting mDNS" in err, err
            else:
                rc = proc.wait(timeout=5)
                _, err = proc.communicate(timeout=5)
                assert rc == 1, (rc, err)
                assert "mDNS IPC lost status=2" in err, err
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait(timeout=5)


def main():
    with tempfile.TemporaryDirectory() as td:
        rt_bin = pathlib.Path(td) / "wireless_runtime"
        compile_runtime(rt_bin)
        run_ipc_loss_case(rt_bin, si_mode=True)
        print("si_mode recovers owned mdnsd after IPC loss without restarting daemon:ok")
        run_ipc_loss_case(rt_bin, si_mode=False)
        print("non-si_mode keeps fail-closed exit=1 on IPC loss:ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
