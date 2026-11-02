"""Native supervisor ownership, bounded recovery and actual child lifecycle."""
import os
from pathlib import Path
import signal
import socket
import subprocess
import tempfile
import time
import unittest
ROOT=Path(__file__).resolve().parents[1]
class SupervisorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build=tempfile.TemporaryDirectory()
        cls.binary=Path(cls.build.name)/'supervisor'
        subprocess.run(['clang','-std=c99','-Wall','-Wextra','-Werror','-DPCM4_HOST_TEST','-Inative',str(ROOT/'native/pcm4_supervisor.c'),'-o',str(cls.binary)],check=True)
    @classmethod
    def tearDownClass(cls):cls.build.cleanup()
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name);self.app=self.root/'app';self.app.mkdir()
        self.ram=self.root/'ram';self.ram.mkdir()
        for name in ['enabled','autostart']:(self.app/name).touch()
        with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as s:
            s.bind(('127.0.0.1',0));guard_port=s.getsockname()[1]
        with socket.socket() as s:
            s.bind(('127.0.0.1',0));runtime_port=s.getsockname()[1]
        self.env=dict(os.environ,PCM4_TEST_BASE=str(self.app),PCM4_TEST_RAM=str(self.ram),PCM4_TEST_GUARD_PORT=str(guard_port),PCM4_TEST_RENDERER_PORT=str(runtime_port))
        self.log=self.ram/'pcm4-renderer-supervisor.log';self.journal=self.ram/'pcm4-supervisor-budget'
        self.attempts=self.root/'attempts';self.child_file=self.root/'child'
        self.processes=[];self.addCleanup(self.cleanup)
    def cleanup(self):
        for p in self.processes:
            if p.poll() is None:p.terminate()
        for p in self.processes:
            try:p.wait(timeout=4)
            except subprocess.TimeoutExpired:p.kill();p.wait()
        if self.child_file.exists():
            try:os.kill(int(self.child_file.read_text()),signal.SIGTERM)
            except ProcessLookupError:pass
    def renderer(self,body):
        p=self.app/'pcm4-projection-runtime';p.write_text('#!/bin/sh\necho attempt >> "'+str(self.attempts)+'"\n'+body+'\n');p.chmod(0o755)
    def start(self,parent=None):
        p=subprocess.Popen([str(self.binary),str(parent or os.getpid())],env=self.env);self.processes.append(p);return p
    def until(self,predicate):
        end=time.monotonic()+4
        while time.monotonic()<end:
            if predicate():return
            time.sleep(.02)
        self.fail('Expected state did not arrive')
    def live_renderer(self):
        self.renderer('echo $$ > "'+str(self.child_file)+'"\ntrap \'exit 0\' TERM\nwhile :; do sleep 0.05; done')
    def test_three_launches_and_persistent_budget(self):
        self.renderer('exit 70');p=self.start();self.assertEqual(p.wait(timeout=5),1)
        self.assertEqual(self.attempts.read_text().splitlines(),['attempt']*3)
        self.assertEqual(self.start().wait(timeout=3),1)
        self.assertEqual(len(self.attempts.read_text().splitlines()),3)
        self.assertIn('Attempt limit reached',self.log.read_text())
    def test_duplicate_check_and_stop(self):
        self.live_renderer();p=self.start();self.until(self.child_file.exists)
        self.assertEqual(self.start().wait(timeout=3),75)
        self.assertEqual(subprocess.run([str(self.binary),'--check'],env=self.env).returncode,75)
        (self.ram/'pcm4-renderer-stop').touch();self.assertEqual(p.wait(timeout=5),0)
        self.assertEqual(subprocess.run([str(self.binary),'--check'],env=self.env).returncode,0)
    def test_supervisor_sigkill_releases_kernel_guard_preserves_budget(self):
        self.live_renderer();p=self.start();self.until(self.child_file.exists)
        child=int(self.child_file.read_text());p.kill();p.wait(timeout=3)
        # Cleanup only this test-created child. Real runtime independently follows its supervisor.
        os.kill(child,signal.SIGTERM);self.child_file.unlink()
        q=self.start();self.until(self.child_file.exists)
        self.assertIn(' '+str(os.getpid())+' 2',self.journal.read_text())
        (self.ram/'pcm4-renderer-stop').touch();self.assertEqual(q.wait(timeout=5),0)
    def test_new_owner_handoff_after_old_owner_exits(self):
        self.live_renderer();owner=subprocess.Popen(['sleep','30']);self.processes.append(owner)
        p=self.start(owner.pid);self.until(self.child_file.exists)
        self.assertEqual(self.start().wait(timeout=3),75)
        owner.terminate();owner.wait(timeout=3);self.assertEqual(p.wait(timeout=5),0)
        self.child_file.unlink();q=self.start();self.until(self.child_file.exists)
        self.assertIn(' '+str(os.getpid())+' 1',self.journal.read_text())
        (self.ram/'pcm4-renderer-stop').touch();self.assertEqual(q.wait(timeout=5),0)
    def test_invalid_journal_fails_closed(self):
        self.journal.write_text('PCM4BUDGET1 truncated');self.renderer('exit 0')
        self.assertEqual(self.start().wait(timeout=3),2);self.assertFalse(self.attempts.exists())
    def test_legacy_flat_lock_is_not_native_ownership(self):
        (self.ram/'pcm4-renderer-supervisor.lock').write_text('legacy evidence')
        self.renderer('rm "'+str(self.app/'autostart')+'"\nexit 0')
        self.assertEqual(self.start().wait(timeout=3),0)
        self.assertEqual((self.ram/'pcm4-renderer-supervisor.lock').read_text(),'legacy evidence')
    def test_inactive_never_launches_or_overwrites_failure_log(self):
        (self.app/'autostart').unlink();self.log.write_text('prior fault');self.renderer('exit 99')
        self.assertEqual(self.start().wait(timeout=3),0)
        self.assertEqual(self.log.read_text(),'prior fault');self.assertFalse(self.attempts.exists())
    def test_vendor_output_bounded_and_health_current(self):
        self.log.write_text('old'*100000)
        self.renderer('i=0\nwhile [ "$i" -lt 1000 ]; do echo vendor; echo vendor-error >&2; i=$((i+1)); done\nexit 70')
        self.assertEqual(self.start().wait(timeout=5),1)
        text=self.log.read_text();self.assertNotIn('vendor',text);self.assertLess(len(text),2048)
        health=(self.ram/'pcm4-supervisor-health.txt').read_text()
        self.assertIn('phase=exhausted',health);self.assertTrue(health.endswith('END1\n'))
    def test_renderer_endpoint_busy_waits_without_consuming_budget(self):
        self.renderer('rm "'+str(self.app/'autostart')+'"\nexit 0')
        with socket.socket() as s:
            s.bind(('127.0.0.1',int(self.env['PCM4_TEST_RENDERER_PORT'])));s.listen()
            p=self.start();time.sleep(.2)
            self.assertFalse(self.attempts.exists());self.assertFalse(self.journal.exists())
        self.assertEqual(p.wait(timeout=5),0);self.assertEqual(len(self.attempts.read_text().splitlines()),1)
    def test_wrapper_preserves_loader_and_clears_preload(self):
        wrapper=(ROOT/'integration/supervisor.sh').read_text().replace('/mnt/app/root/pcm4-projection',str(self.app))
        executable=self.app/'pcm4-supervisor';capture=self.root/'environment'
        executable.write_text('#!/bin/sh\necho "$LD_LIBRARY_PATH|${LD_PRELOAD-unset}|$1" > "'+str(capture)+'"\n');executable.chmod(0o755)
        script=self.root/'wrapper.sh';script.write_text(wrapper)
        subprocess.run(['sh',str(script),str(os.getpid())],check=True)
        self.assertEqual(capture.read_text().strip(),'/lib:/mnt/app/root/lib-target:/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib|unset|'+str(os.getpid()))
if __name__=='__main__':unittest.main()
