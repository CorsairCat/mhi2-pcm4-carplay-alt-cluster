"""Shell supervision: isolated children, complete progress, bounded recovery.

Optional arguments exercise the actual host renderer with a synthetic decoder.
Production polling is shortened only in these isolated fixtures.
"""
import shutil
import os
from pathlib import Path
import shlex
import signal
import socket
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = LIBRARY = None
if len(sys.argv) == 3:
    RUNTIME, LIBRARY = map(lambda p: str(Path(p).resolve()), sys.argv[1:])
    sys.argv[1:] = []


# The unit runs this script with QNX ksh; Debian's sh (dash) won't let a
# function replace a special builtin such as unset, so use ksh/mksh when present.
UNIT_SHELL = shutil.which('ksh') or shutil.which('mksh') or 'sh'

class ShellSupervisorTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.app = self.root / 'app'; self.app.mkdir()
        self.ram = self.root / 'ram'; self.ram.mkdir()
        for flag in ['enabled', 'autostart']: (self.app / flag).touch()
        self.script = self.root / 'supervisor.sh'
        self.source = (ROOT / 'integration/supervisor.sh').read_text()
        self.source = self.source.replace('/mnt/app/root/pcm4-projection', str(self.app))
        self.source = self.source.replace('ram=/tmp', 'ram=' + shlex.quote(str(self.ram)))
        self.source = self.source.replace('sleep 1', 'sleep 0.05').replace('sleep 2', 'sleep 0.05')
        self.source = self.source.replace('sleep "$1"', 'sleep 0.05')
        self.script.write_text(self.source)
        self.log = self.ram / 'pcm4-renderer-supervisor.log'
        self.lock = self.ram / 'pcm4-renderer-supervisor.lock'
        self.health = self.ram / 'pcm4-runtime-health.txt'
        self.calls = self.root / 'calls'
        self.children = []
        self.addCleanup(self.stop_all)

    def stop_all(self):
        for p in self.children:
            if p.poll() is None: p.terminate()
        for p in self.children:
            try: p.wait(timeout=4)
            except subprocess.TimeoutExpired: p.kill(); p.wait()

    def until(self, predicate, timeout=4):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if predicate(): return
            time.sleep(.02)
        self.fail('State did not arrive: ' + (self.log.read_text() if self.log.exists() else 'no log'))

    def fake(self, mode):
        body = '''import os, signal, time
from pathlib import Path
calls=Path(CALLS); calls.open('a').write(str(os.getpid())+'\\n')
if MODE=='exit': raise SystemExit(70)
if MODE=='ignore': signal.signal(signal.SIGTERM, signal.SIG_IGN)
i=0
while True:
    if MODE in ['progress','wrong-pid','incomplete']:
        i+=1
        pid=os.getpid() if MODE!='wrong-pid' else os.getppid()
        text='PCM4HEALTH1\\npid=%s\\nmonotonic_ms=%s\\ndecoded_frames=1\\n'%(pid,i)
        if MODE!='incomplete':text+='END1\\n'
        Path(__HEALTH_PATH__).write_text(text)
    time.sleep(.01)
'''
        body = body.replace('CALLS', repr(str(self.calls))).replace('MODE', repr(mode)).replace('__HEALTH_PATH__', repr(str(self.health)))
        runtime = self.app / 'pcm4-projection-runtime'
        runtime.write_text('#!' + sys.executable + '\n' + body); runtime.chmod(0o755)

    def start(self, owner=None, env=None):
        p = subprocess.Popen([UNIT_SHELL, str(self.script), str(owner or os.getpid())],
                             env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.children.append(p); return p

    def count(self):
        return len(self.calls.read_text().splitlines()) if self.calls.exists() else 0

    def test_crashes_have_three_launches_and_release_lock(self):
        self.fake('exit'); p = self.start()
        self.assertEqual(p.wait(timeout=4), 1)
        self.assertEqual(self.count(), 3); self.assertFalse(self.lock.exists())
        self.assertLess(self.log.stat().st_size, 2048)

    def test_static_picture_progress_stays_healthy_and_stop_cleans_up(self):
        self.fake('progress'); p = self.start()
        self.until(lambda: self.log.exists() and 'progress confirmed' in self.log.read_text())
        time.sleep(1.1)  # More than one shortened timeout; frame count stays one.
        self.assertIsNone(p.poll()); self.assertEqual(self.count(), 1)
        (self.ram / 'pcm4-renderer-stop').touch()
        self.assertEqual(p.wait(timeout=3), 0); self.assertFalse(self.lock.exists())

    def test_missing_wrong_and_partial_progress_get_bounded_recovery(self):
        for mode in ['hang', 'wrong-pid', 'incomplete', 'ignore']:
            with self.subTest(mode=mode):
                self.calls.unlink(missing_ok=True); self.health.unlink(missing_ok=True)
                self.fake(mode); p = self.start()
                self.assertEqual(p.wait(timeout=6), 1)
                self.assertEqual(self.count(), 3)
                self.assertEqual(self.log.read_text().count('progress timeout:'), 3)
                self.assertFalse(self.lock.exists())

    def test_duplicate_retains_owner_and_stale_lock_requires_restart(self):
        self.fake('progress'); p = self.start(); self.until(lambda: self.count() == 1)
        self.assertEqual(self.start().wait(timeout=2), 2)
        self.assertIsNone(p.poll()); self.assertEqual(self.count(), 1)
        p.terminate(); self.assertEqual(p.wait(timeout=3), 0)
        self.lock.touch()
        self.assertEqual(self.start().wait(timeout=2), 2)
        self.assertTrue(self.lock.exists()); self.assertEqual(self.count(), 1)

    def test_legacy_unset_failure_is_not_called_when_preload_absent(self):
        self.script.write_text(self.source.replace('set -u', 'unset() { return 1; }\nset -u', 1))
        self.fake('exit'); env = dict(os.environ); env.pop('LD_PRELOAD', None)
        self.assertEqual(self.start(env=env).wait(timeout=4), 1)
        self.assertEqual(self.count(), 3)

    def test_owner_loss_stops_own_child(self):
        self.fake('progress'); owner = subprocess.Popen(['sleep', '20']); self.children.append(owner)
        p = self.start(owner.pid); self.until(lambda: self.count() == 1)
        owner.terminate(); owner.wait(timeout=2)
        self.assertEqual(p.wait(timeout=3), 0); self.assertEqual(self.count(), 1)

    def test_disabled_never_launches(self):
        self.fake('progress'); (self.app / 'autostart').unlink()
        self.assertEqual(self.start().wait(timeout=2), 0)
        self.assertEqual(self.count(), 0); self.assertFalse(self.lock.exists())

    def test_failed_delay_stops_without_exhausting_launches(self):
        self.fake('progress')
        self.script.write_text(self.source.replace('set -u', 'sleep() { return 1; }\nset -u', 1))
        p = self.start()
        self.assertEqual(p.wait(timeout=2), 2)
        self.assertEqual(self.log.read_text().count('Renderer launch '), 1)
        self.assertIn('delay failed', self.log.read_text())

    def test_failed_backoff_stops_after_first_exited_child(self):
        self.fake('exit')
        replacement = '''pause_checked() {
    if [ "$1" = 2 ]; then return 1; fi
    sleep 0.05
}
'''
        self.script.write_text(self.source.replace('echo "PCM4 shell supervisor starting:', replacement+'echo "PCM4 shell supervisor starting:', 1))
        self.assertEqual(self.start().wait(timeout=2), 2)
        self.assertEqual(self.count(), 1); self.assertFalse(self.lock.exists())

    def test_failed_signals_never_wait_on_live_child_or_relaunch(self):
        for mode in ['term-fails', 'kill-fails', 'kill-no-effect']:
            with self.subTest(mode=mode):
                self.calls.unlink(missing_ok=True); self.health.unlink(missing_ok=True)
                self.lock.unlink(missing_ok=True)
                self.fake('ignore' if mode != 'term-fails' else 'progress')
                action = 'return 0' if mode == 'kill-no-effect' else 'return 1'
                which = '-TERM|-KILL' if mode == 'term-fails' else '-KILL'
                shim = 'kill() { case "$1" in '+which+') '+action+' ;; *) command kill "$@" ;; esac; }\n'
                self.script.write_text(self.source.replace('set -u', shim+'set -u', 1))
                p = self.start(); self.until(lambda: self.count() == 1)
                child = int(self.calls.read_text().splitlines()[0])
                try:
                    p.terminate()
                    self.assertEqual(p.wait(timeout=2), 2)
                    self.assertTrue(self.lock.exists()); self.assertEqual(self.count(), 1)
                    self.assertIn('retaining lock', self.log.read_text())
                    self.assertEqual(self.start().wait(timeout=2), 2)
                finally:
                    try: os.kill(child, signal.SIGKILL)
                    except ProcessLookupError: pass

    def test_fifo_health_rejected_without_blocking(self):
        self.fake('hang'); os.mkfifo(self.health)
        self.assertEqual(self.start().wait(timeout=5), 1)
        self.assertEqual(self.count(), 3)
        self.assertEqual(self.log.read_text().count('progress timeout:'), 3)
        self.assertFalse(self.lock.exists())

    def test_log_open_failure_never_launches(self):
        self.fake('exit'); self.log.mkdir()
        self.assertNotEqual(self.start().wait(timeout=2), 0)
        self.assertEqual(self.count(), 0); self.assertFalse(self.lock.exists())

    def test_qnx_named_ram_file_metadata_is_accepted(self):
        self.fake('progress')
        # Host cannot create QNX S_IFNAM. Inject that type's documented metadata
        # while retaining real snapshot reads, live child identity and progress.
        source = self.source.replace('[ ! -f "$ram/pcm4-runtime-health.txt" ]', '[ 1 = 1 ]')
        source = source.replace('set -u', 'ls() { echo "nrw------- 1 0 0 512 Jan 01 00:00 health"; }\nset -u', 1)
        self.script.write_text(source)
        p = self.start()
        self.until(lambda: self.log.exists() and 'progress confirmed' in self.log.read_text())
        time.sleep(1.1); self.assertIsNone(p.poll()); self.assertEqual(self.count(), 1)
        (self.ram / 'pcm4-renderer-stop').touch()
        self.assertEqual(p.wait(timeout=2), 0)

    @unittest.skipUnless(RUNTIME, 'Actual runtime supplied by tools/test_pcm4_runtime.sh')
    def test_actual_renderer_decodes_and_holds_static_frame(self):
        marker = Path('/tmp/pcm4-cluster-ready')
        self.assertFalse(marker.exists())
        wrapper = self.app / 'pcm4-projection-runtime'
        wrapper.write_text('#!/bin/sh\nshift 2\nexec ' + shlex.quote(RUNTIME) + ' --enable ' + shlex.quote(LIBRARY) + ' "$@"\n')
        wrapper.chmod(0o755)
        self.script.write_text(self.source.replace('sleep 0.05', 'sleep 0.25'))
        p = self.start(env=dict(os.environ, PCM4_TEST_RUNTIME_HEALTH=str(self.health)))
        client = None
        try:
            for _ in range(150):
                try: client = socket.create_connection(('127.0.0.1', 19820), timeout=.1); break
                except ConnectionRefusedError: time.sleep(.02)
            self.assertIsNotNone(client)
            data = b'\0\0\0\1\x67\0\0\0\0\1\x68\0\0\0\0\1\x65\xaa'
            client.sendall(b'P4AU' + len(data).to_bytes(4, 'little') + data)
            self.until(marker.exists)
            time.sleep(4.2)
            self.assertIsNone(p.poll()); self.assertTrue(marker.exists())
            self.assertNotIn('timeout:', self.log.read_text())
            (self.ram / 'pcm4-renderer-stop').touch()
            self.assertEqual(p.wait(timeout=4), 0)
            self.assertFalse(marker.exists())
        finally:
            if client: client.close()

    @unittest.skipUnless(RUNTIME, 'Actual runtime supplied by tools/test_pcm4_runtime.sh')
    def test_actual_renderer_quiet_progress_and_blocked_decoder(self):
        marker = Path('/tmp/pcm4-cluster-ready')
        self.assertFalse(marker.exists(), 'Refuse existing readiness marker')
        wrapper = self.app / 'pcm4-projection-runtime'
        wrapper.write_text('#!/bin/sh\nshift 2\nexec ' + shlex.quote(RUNTIME) + ' --enable ' + shlex.quote(LIBRARY) + ' "$@"\n')
        wrapper.chmod(0o755)
        # Give healthy runtime's one-second health writer a >3s grace period.
        self.script.write_text(self.source.replace('sleep 0.05', 'sleep 0.25'))
        env = dict(os.environ, PCM4_TEST_RUNTIME_HEALTH=str(self.health), PCM4_MOCK_DECODE_HANG='1')
        p = self.start(env=env)
        client = None
        try:
            for _ in range(150):
                try: client = socket.create_connection(('127.0.0.1', 19820), timeout=.1); break
                except ConnectionRefusedError: time.sleep(.02)
            self.assertIsNotNone(client)
            time.sleep(4.2)  # Quiet video survives longer than shell's timeout.
            self.assertIsNone(p.poll()); self.assertNotIn('timeout:', self.log.read_text())
            data = b'\0\0\0\1\x67\0\0\0\0\1\x68\0\0\0\0\1\x65\xaa'
            client.sendall(b'P4AU' + len(data).to_bytes(4, 'little') + data)
            # Fifteen 250ms polls plus the final 1s health publication and shell
            # overhead can exceed the ordinary 4s fixture wait.
            self.until(lambda: 'progress timeout:' in self.log.read_text(), timeout=8)
            (self.ram / 'pcm4-renderer-stop').touch()
            self.assertEqual(p.wait(timeout=5), 0)
            self.assertFalse(marker.exists())
        finally:
            if client: client.close()


if __name__ == '__main__': unittest.main()
