"""Host checks for SD preparation, review gates and background teardown."""
import hashlib
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import threading
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('prepare', ROOT / 'tools/prepare_pcm4_gem.py')
prepare = importlib.util.module_from_spec(spec)
spec.loader.exec_module(prepare)

class GemTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.helper_temp = tempfile.TemporaryDirectory()
        cls.host_tools = Path(cls.helper_temp.name) / 'pcm4tools'
        subprocess.run(['cc', '-std=c99', '-Wall', '-Wextra', '-Werror',
                        str(ROOT/'native/pcm4_shell_tools.c'), '-o', str(cls.host_tools)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.helper_temp.cleanup()

    def prepare(self, *args, **kwargs):
        prepare.prepare(*args, **kwargs)
        shutil.copyfile(self.host_tools, self.sd/'pcm4-tests/pcm4tools.exe')
        (self.sd/'pcm4-tests/pcm4tools.exe').chmod(0o755)

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.sd = self.root / 'sd'
        (self.sd / 'esd').mkdir(parents=True)
        self.original = b'screen existing main\r\n'
        (self.sd / 'esd/Launcher-sda0.esd').write_bytes(self.original)
        self.kit = self.root / 'kit'
        self.integration = self.root / 'integration'
        for directory, names in [(self.kit, ['run-mock-tests.sh', 'collect.sh', 'health.sh', 'bin/diag-stdio.so', 'bin/pcm4-render-test', 'media/pattern.pc4t']),
                                 (self.integration, ['install.sh', 'control.sh', 'manifest', 'pcm4-verify', 'supervisor.sh', 'pcm4-projection-runtime'])]:
            for name in names:
                path = directory / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('#!/bin/sh\nexit 0\n')
                path.chmod(0o755)
            manifest = ''.join(hashlib.sha256((directory/n).read_bytes()).hexdigest() + '  ' + n + '\n' for n in names)
            (directory / 'SHA256SUMS').write_text(manifest)

    def test_helper_preserves_nonempty_directories(self):
        before = int(subprocess.check_output([str(self.host_tools), 'monotonic-ms']))
        after = int(subprocess.check_output([str(self.host_tools), 'monotonic-ms']))
        self.assertGreaterEqual(after, before)
        result = subprocess.run([str(self.host_tools), 'stamp'], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0)
        self.assertRegex(result.stdout, r'^\d{8}-\d{6}\n$')
        folder = self.root/'lock'
        folder.mkdir()
        (folder/'evidence').write_text('retain')
        result = subprocess.run([str(self.host_tools), 'rmdir', str(folder)], capture_output=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual((folder/'evidence').read_text(), 'retain')
        (folder/'evidence').unlink()
        subprocess.run([str(self.host_tools), 'rmdir', str(folder)], check=True)
        self.assertFalse(folder.exists())

    def test_preflight_stops_when_no_candidate_port_is_available(self):
        self.prepare(self.sd,self.kit,self.integration)
        project=self.sd/'pcm4-tests'
        (project/'stage2-reviewed').touch()
        (project/'controlled/ports.sh').write_text('#!/bin/sh\necho "ports blocked"\nexit 2\n')
        marker=self.root/'installer-ran'
        (project/'integration/install.sh').write_text('#!/bin/sh\ntouch "'+str(marker)+'"\n')
        result=subprocess.run(['sh',str(project/'dispatch.sh'),'preflight'],cwd=project,
                              capture_output=True,text=True)
        self.assertEqual(result.returncode,2,result.stdout+result.stderr)
        self.assertIn('ports blocked',result.stdout)
        self.assertFalse(marker.exists())

    def test_command_check_executes_and_cleans_up_on_failure(self):
        self.prepare(self.sd, self.kit, self.integration)
        project = self.sd/'pcm4-tests'
        shim = self.root/'shim'
        shim.mkdir()
        for name, text in {
            'uname': 'echo QNX', 'mount': ':', 'pidin': 'echo pidin-ok',
            'on': 'shift 2; exec "$@"'
        }.items():
            path = shim/name
            path.write_text('#!/bin/sh\n'+text+'\n')
            path.chmod(0o755)
        script = project/'check-commands.sh'
        source = script.read_text().replace('/net/mmx/fs/sda0/pcm4-tests', str(project))
        source = source.replace('export PATH=', 'export PATH='+str(shim)+':'+os.defpath+':', 1)
        script.write_text(source)
        result = subprocess.run(['sh', '-x', str(script)], capture_output=True, text=True, timeout=8)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('COMMAND CHECK PASS', result.stdout)
        self.assertFalse(list(project.glob('cmdcheck-*')))
        (shim/'cp').write_text('#!/bin/sh\nexit 126\n')
        (shim/'cp').chmod(0o755)
        result = subprocess.run(['sh', '-x', str(script)], capture_output=True, text=True, timeout=8)
        self.assertEqual(result.returncode, 126, result.stdout+result.stderr)
        self.assertNotIn('COMMAND CHECK PASS', result.stdout)
        self.assertFalse(list(project.glob('cmdcheck-*')))

    def test_status_and_collection_accept_nonregular_ram_objects(self):
        self.prepare(self.sd, self.kit, self.integration)
        project = self.sd/'pcm4-tests'
        volatile = self.root/'ram'
        volatile.mkdir()
        ready = volatile/'pcm4-cluster-ready'
        os.mkfifo(ready)
        self.assertFalse(ready.is_file())
        for name in ['action.sh','dispatch.sh']:
            script = project/name
            source = script.read_text().replace('/net/mmx/fs/sda0/pcm4-tests',str(project))
            source = source.replace('/tmp/pcm4-',str(volatile/'pcm4-'))
            source = source.replace('[ "$(uname -s)" = QNX ]','[ 1 = 1 ]')
            script.write_text(source)
        content = 'PCM4READY1\n123\n456\n'
        def writer():
            with ready.open('w') as stream: stream.write(content)
        def run(args, **kwargs):
            thread = threading.Thread(target=writer,daemon=True)
            thread.start()
            result = subprocess.run(args,capture_output=True,text=True,timeout=5,**kwargs)
            thread.join(timeout=1)
            self.assertFalse(thread.is_alive(),result.stdout+result.stderr)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            return result
        result = run(['sh',str(project/'action.sh'),'status'])
        self.assertIn(content,result.stdout)
        (project/'controlled/collect.sh').write_text('#!/bin/sh\nmkdir "$1"\n')
        (project/'controlled/health.sh').write_text('#!/bin/sh\nmkdir "$1"\n')
        run(['sh',str(project/'dispatch.sh'),'collect-enabled'],cwd=project)
        output = list((project/'logs').glob('*-enabled-collection/readiness.txt'))
        self.assertEqual(len(output),1)
        self.assertEqual(output[0].read_text(),content)

    def test_failed_flush_still_attempts_app_readonly(self):
        self.prepare(self.sd, self.kit, self.integration)
        project=self.sd/'pcm4-tests'
        app=self.root/'app';app.mkdir()
        control=app/'control.sh';control.write_text('#!/bin/sh\necho disabled\n')
        calls=self.root/'mount-calls'
        script=project/'action.sh'
        source=script.read_text().replace('/net/mmx/fs/sda0/pcm4-tests',str(project))
        source=source.replace('/mnt/app/root/pcm4-projection',str(app))
        source=source.replace('/tmp/pcm4-cluster-disable',str(app/'disable'))
        source=source.replace('[ "$(uname -s)" = QNX ]','[ 1 = 1 ]')
        source=source.replace('set -eu','sync() { return 7; }\nmount() { echo "$*" >> "'+str(calls)+'"; return 0; }\nset -eu',1)
        script.write_text(source)
        result=subprocess.run(['sh',str(script),'stop'],capture_output=True,text=True,timeout=5)
        self.assertEqual(result.returncode,2,result.stdout+result.stderr)
        self.assertEqual(calls.read_text().splitlines(),['-uw /mnt/app','-ur /mnt/app'])
        self.assertIn('cleanup failed',result.stdout)
        self.assertFalse((project/'state/action.lock').exists())

    def test_enabled_collection_records_processes_flags_and_identity_failures(self):
        self.prepare(self.sd,self.kit,self.integration)
        project=self.sd/'pcm4-tests'
        (project/'logs').mkdir()
        (project/'state/worker.lock').mkdir(parents=True)
        (project/'state/worker.lock/pid').write_text('123\n')
        (project/'controlled/collect.sh').write_text('#!/bin/sh\nmkdir "$1"\n')
        (project/'controlled/health.sh').write_text('#!/bin/sh\nmkdir "$1"\n')
        app=self.root/'installed';app.mkdir()
        (app/'enabled').touch()
        (project/'integration/manifest').write_text('control.sh|'+str(app/'control.sh')+'|755|'+'a'*64+'|NEW\n')
        (project/'integration/pcm4-verify').write_text('#!/bin/sh\necho IDENTITY-MISMATCH >&2\nexit 2\n')
        shim=self.root/'shim';shim.mkdir()
        pidin=shim/'pidin'
        pidin.write_text('''#!/bin/sh
echo "pidin $*"
case "$*" in ar) echo '123 pcm4-projection-runtime --enable' ;; '-p dio_manager mem') echo 'libpcm4-carplay.so mapped' ;; '-p j9 mem') exit 7 ;; esac
''')
        pidin.chmod(0o755)
        script=project/'dispatch.sh'
        source=script.read_text().replace('/mnt/app/root/pcm4-projection',str(app))
        source=source.replace('/tmp/pcm4-',str(self.root/'absent-'))
        script.write_text(source)
        env=dict(os.environ,PATH=str(shim)+':'+os.environ['PATH'])
        result=subprocess.run(['sh',str(script),'collect-enabled'],cwd=project,env=env,capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        output=next((project/'logs').glob('*-enabled-collection'))
        self.assertIn('123 pcm4-projection-runtime',(output/'processes.txt').read_text())
        self.assertIn('libpcm4-carplay.so mapped',(output/'dio_manager-mappings.txt').read_text())
        self.assertIn('j9 mappings FAILED',(output/'runtime-diagnostics.txt').read_text())
        self.assertIn('PRESENT: '+str(app/'enabled'),(output/'runtime-state.txt').read_text())
        self.assertIn('IDENTITY FAILED',(output/'installed-identities.txt').read_text())
        self.assertEqual((output/'saved-worker-pid.txt').read_text(),'123\n')
        self.assertTrue((project/'state/worker.lock').is_dir())

    def test_probe_supplies_factory_j9_loader_environment_without_installed_edits(self):
        self.prepare(self.sd,self.kit,self.integration)
        project=self.sd/'pcm4-tests'
        app=self.root/'installed';app.mkdir()
        j9=self.root/'j9'
        j9.write_text('''#!/bin/sh
case "$LD_LIBRARY_PATH" in /ifs/jre/bin:*) ;; *) echo 'libj9vm23.so missing'; exit 71 ;; esac
[ "$JAVA_HOME" = /ifs/jre ] || exit 72
echo "$JAVA_HOME" > "'''+str(self.root/'probe-env')+'''"
echo "$LD_LIBRARY_PATH" >> "'''+str(self.root/'probe-env')+'''"
echo "$*" >> "'''+str(self.root/'probe-env')+'''"
echo 'J9 loader fixture passed'
''')
        j9.chmod(0o755)
        control=app/'control.sh'
        control.write_text((ROOT/'integration/control.sh').read_text().replace('/ifs/jre/bin/j9',str(j9)))
        original=control.read_bytes()
        env=dict(os.environ,LD_LIBRARY_PATH='/lib:/eso/lib')
        env.pop('JAVA_HOME',None)
        # Reproduce the omitted path using the actual existing control script.
        failed=subprocess.run(['sh',str(control),'probe'],env=env,capture_output=True,text=True)
        self.assertEqual(failed.returncode,71)
        dispatch=project/'dispatch.sh'
        source=dispatch.read_text().replace('/mnt/app/root/pcm4-projection',str(app))
        dispatch.write_text(source)
        result=subprocess.run(['sh',str(dispatch),'probe'],cwd=project,env=env,capture_output=True,text=True)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        observed=(self.root/'probe-env').read_text()
        self.assertIn('/ifs/jre/bin:/mnt/app/eso/hmi/graphics:/mnt/app/eso/hmi/lsd:/lib:/eso/lib',observed)
        self.assertIn('-jcl:foun11 -Xbootclasspath:',observed)
        self.assertIn('local.pcm4.LoadProbe',observed)
        self.assertEqual(control.read_bytes(),original)
        self.assertFalse((app/'enabled').exists())

    def test_menu_preserves_original_and_is_locked(self):
        self.prepare(self.sd, self.kit, self.integration)
        menu = self.sd / 'esd/Launcher-sda0.esd'
        self.assertTrue(menu.read_bytes().startswith(self.original))
        self.assertEqual(menu.with_name(menu.name + '.before-pcm4').read_bytes(), self.original)
        for action, _ in prepare.ACTIONS:
            self.assertTrue((self.sd/'pcm4-tests'/f'{action}.sh').is_file())
        self.assertFalse((self.sd/'pcm4-tests/stage2-reviewed').exists())
        self.assertIn(b'SD CHECK r7-menu3', menu.read_bytes())
        for action, _ in prepare.ACTIONS:
            self.assertTrue((self.sd/'esd/scripts'/f'pcm4-{action}.sh').is_file())
        with self.assertRaises(ValueError):
            self.prepare(self.sd, self.kit, self.integration)

    def test_early_entry_records_diagnostic_and_dispatch_failure(self):
        self.prepare(self.sd, self.kit, self.integration)
        project = self.sd/'pcm4-tests'
        entry = project/'entry.sh'
        entry.write_text(entry.read_text().replace('/net/mmx/fs/sda0/pcm4-tests', str(project)))
        # QNX's supplied shell environment may have no printf command.
        entry.write_text(entry.read_text().replace('action=${1-}',
            'printf() { echo "printf unavailable" >&2; return 127; }\naction=${1-}'))
        marker = project/'unexpected-dispatch'
        (project/'action.sh').write_text('#!/bin/sh\necho invoked > "'+str(marker)+'"\necho DISPATCH-ERROR >&2\nexit 7\n')
        def run(action):
            return subprocess.run(['sh', str(entry), action], capture_output=True, text=True, timeout=5)
        result = run('diagnostic')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('ENTRY PASS', result.stdout)
        self.assertFalse(marker.exists())
        self.assertIn('ENTRY PASS', (project/'entry-diagnostic.txt').read_text())
        (project/'check-commands.sh').write_text('#!/bin/sh\nexit 0\n')
        result = run('stage0')
        self.assertEqual(result.returncode, 7)
        self.assertIn('DISPATCH-ERROR', result.stdout)
        self.assertIn('Dispatcher returned: exit=7', (project/'entry-stage0.txt').read_text())
        marker.unlink()
        (project/'check-commands.sh').write_text('#!/bin/sh\nexit 126\n')
        result = run('stage0')
        self.assertEqual(result.returncode, 126)
        self.assertFalse(marker.exists())
        self.assertIn('no native tests started', result.stdout)

    def test_custom_module_is_safe_when_sourced(self):
        self.prepare(self.sd, self.kit, self.integration)
        module = self.sd/'mod'
        marker = self.root/'diagnostic-called'
        (module/'custom.sh').write_text('#!/bin/sh\necho diagnostic > "'+str(marker)+'"\n')
        command = module/'command.sh'
        result = subprocess.run(['sh', '-c', '. "$1"', 'mib-setup', str(command)])
        self.assertEqual(result.returncode, 0)
        self.assertFalse(marker.exists())
        result = subprocess.run(['sh', str(command)])
        self.assertEqual(result.returncode, 0)
        self.assertTrue(marker.exists())

    def test_sdcheck_needs_no_entry_log(self):
        self.prepare(self.sd, self.kit, self.integration)
        project = self.sd/'pcm4-tests'
        entry = project/'entry.sh'
        entry.write_text(entry.read_text().replace('/net/mmx/fs/sda0/pcm4-tests', str(project)))
        probe = project/'sdprobe.exe'
        probe.write_text('#!/bin/sh\necho "FAIL open: errno=30 (Read-only file system)"\nexit 2\n')
        probe.chmod(0o755)
        result = subprocess.run(['sh', str(entry), 'sdcheck'], capture_output=True, text=True, timeout=5)
        self.assertEqual(result.returncode, 2)
        self.assertIn('errno=30', result.stdout)
        self.assertFalse(list(project.glob('entry-*.txt')))

    def test_local_sd_remount_checks_writes_and_bounds_device(self):
        self.prepare(self.sd, self.kit, self.integration)
        project = self.sd/'pcm4-tests'
        script = project/'sd-rw.sh'
        source = script.read_text().replace('/net/mmx/fs/sda0/pcm4-tests', str(project)).replace('/fs/sda0', str(self.sd))
        source = source.replace('[ "$(uname -s)" = QNX ]', '[ 1 = 1 ]')
        counter = self.root/'probe-counter'
        calls = self.root/'mount-calls'
        probe = project/'sdprobe.exe'
        probe.chmod(0o755)
        for passes_at, device, expected, mounts in [
            (1, '/dev/sdcard0t11', 0, 0),
            (2, '/dev/sdcard0t11', 0, 1),
            (3, '/dev/sdcard0t11', 0, 2),
            (99, '/dev/sdcard0t11', 2, 2),
            (99, '/mnt/app', 2, 1),
        ]:
            with self.subTest(passes_at=passes_at, device=device):
                counter.unlink(missing_ok=True);calls.unlink(missing_ok=True)
                probe.write_text('#!/bin/sh\nn=0\n[ ! -f "'+str(counter)+'" ] || n=$(cat "'+str(counter)+'")\nn=$((n+1))\necho "$n" > "'+str(counter)+'"\n[ "$n" -ge '+str(passes_at)+' ]\n')
                shim = '''mount() { printf '%s\\n' "$*" >> "'''+str(calls)+'''"; return 0; }
df() { printf '%s\\n' "'''+device+' 1 1 1 1 '+str(self.sd)+'''"; }
'''
                script.write_text(source.replace('[ 1 = 1 ]', shim+'[ 1 = 1 ]', 1))
                result = subprocess.run(['sh', str(script)], capture_output=True, text=True, timeout=5)
                self.assertEqual(result.returncode, expected, result.stdout+result.stderr)
                lines = calls.read_text().splitlines() if calls.exists() else []
                self.assertEqual(len(lines), mounts, lines)
                self.assertTrue(all(str(self.sd) in row for row in lines), lines)
                self.assertFalse(any('/mnt/app' in row for row in lines), lines)

    def test_entry_retries_only_sd_mount_before_dispatch(self):
        self.prepare(self.sd, self.kit, self.integration)
        project = self.sd/'pcm4-tests'
        entry = project/'entry.sh'
        entry.write_text(entry.read_text().replace('/net/mmx/fs/sda0/pcm4-tests', str(project)))
        # A directory at the log path simulates a failed initial creation.
        # The fake mount removes it to simulate restoring write access.
        log = project/'entry-diagnostic.txt'
        log.mkdir()
        marker = self.root/'mount-called'
        text = entry.read_text().replace('remounted=no', '''mount() {
    printf '%s %s\\n' "$1" "$2" > "'''+str(marker)+'''"
    rmdir "'''+str(log)+'''"
}
remounted=no''')
        entry.write_text(text)
        result = subprocess.run(['sh', str(entry), 'diagnostic'], capture_output=True, text=True, timeout=5)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertEqual(marker.read_text(), '-uw '+str(self.sd)+'\n')
        self.assertIn('SD writable-mount retry: yes', log.read_text())
        self.assertIn('ENTRY PASS', result.stdout)
        # A refused SD update stops before dispatch and never tries app mounts.
        log.unlink();log.mkdir()
        entry.write_text(text.replace('rmdir "'+str(log)+'"', 'return 9'))
        result = subprocess.run(['sh', str(entry), 'diagnostic'], capture_output=True, text=True, timeout=5)
        self.assertEqual(result.returncode, 2)
        self.assertIn('no tests started', result.stdout)

    def test_update_card_and_modified_package_rejected_without_mutation(self):
        (self.sd/'Swdlautorun.txt').touch()
        with self.assertRaises(ValueError): self.prepare(self.sd, self.kit, self.integration)
        (self.sd/'Swdlautorun.txt').unlink()
        (self.kit/'run-mock-tests.sh').write_text('changed')
        with self.assertRaises(ValueError): self.prepare(self.sd, self.kit, self.integration)
        self.assertEqual((self.sd/'esd/Launcher-sda0.esd').read_bytes(), self.original)
        self.assertFalse((self.sd/'pcm4-tests').exists())

    def test_stage4_stop_is_separate_from_uninstall(self):
        self.prepare(self.sd,self.kit,self.integration)
        menu=(self.sd/'pcm4-tests/pcm4-menu.esd').read_text()
        screen=menu.split('screen PCM4_Stage4 PCM4_tests',1)[1].split('screen PCM4_Stage5',1)[0]
        self.assertIn('/pcm4-stop.sh',screen)
        self.assertIn('/pcm4-status.sh',screen)
        self.assertIn('RESTORE originals (UNINSTALL)',screen)
        self.assertNotIn('STOP and RESTORE',screen)

    def test_stage5_requires_separate_stage4_approval(self):
        with self.assertRaises(ValueError):
            self.prepare(self.sd, self.kit, self.integration, stage4_approved=True)
        self.prepare(self.sd, self.kit, self.integration, approved=True)
        self.assertFalse((self.sd/'pcm4-tests/stage4-reviewed').exists())
        dispatch=(ROOT/'gem/dispatch.sh').read_text()
        self.assertIn('[ -f stage4-reviewed ]',dispatch)

    def test_stage4_rejects_installed_payload_mismatch_before_context_or_launch(self):
        self.prepare(self.sd,self.kit,self.integration)
        project=self.sd/'pcm4-tests';(project/'state').mkdir()
        (project/'stage2-reviewed').touch()
        app=self.root/'installed';app.mkdir();(app/'enabled').touch()
        (project/'integration/manifest').write_text('control.sh|'+str(app/'control.sh')+'|755|'+'a'*64+'|NEW\n')
        (project/'integration/pcm4-verify').write_text('#!/bin/sh\nexit 2\n')
        (project/'pattern-context.sh').write_text('#!/bin/sh\ntouch context-checked\n')
        script=project/'dispatch.sh'
        script.write_text(script.read_text().replace('/mnt/app/root/pcm4-projection',str(app)))
        (project/'stage4-reviewed').touch()  # Isolated test fixture only.
        for action in ['stage4','stage5-enable']:
            result=subprocess.run(['sh',str(script),action],cwd=project,capture_output=True,text=True)
            self.assertEqual(result.returncode,2,result.stdout+result.stderr)
            self.assertIn('Installed candidate differs',result.stdout)
            self.assertFalse((project/'context-checked').exists())
            self.assertFalse((project/'state/worker.lock').exists())

    def test_restart_lock_recovery_requires_valid_idle_process_evidence(self):
        self.prepare(self.sd,self.kit,self.integration)
        project=self.sd/'pcm4-tests'
        state=project/'state';state.mkdir()
        (state/'action.lock').mkdir()
        (project/'logs').mkdir()
        (project/'stage2-reviewed').touch()
        app=self.root/'app';app.mkdir();(app/'enabled').touch()
        (project/'pattern-context.sh').write_text('#!/bin/sh\nexit 0\n')
        # Isolate launch/recovery; production workers are exercised below.
        (project/'action.sh').write_text('#!/bin/sh\nsleep 2\n')
        script=project/'dispatch.sh'
        script.write_text(script.read_text().replace('/mnt/app/root/pcm4-projection',str(app)).replace('/tmp/pcm4-',str(app/'pcm4-')))
        shim=self.root/'shim';shim.mkdir()
        pidin=shim/'pidin';pidin.touch();pidin.chmod(0o755)
        env=dict(os.environ,PATH=str(shim)+':'+os.environ['PATH'])
        cases=[
            ('valid idle', '', 0, True),
            ('query failed', '', 7, False),
            ('saved pid reused', '424242 unrelated-service', 0, False),
            ('live renderer', '22 /mnt/app/root/pcm4-projection-runtime', 0, False),
            ('live supervisor', '22 sh /sd/action.sh --mmx worker renderer', 0, False),
            ('live control', '22 sh /app/control.sh renderer', 0, False),
            ('live pattern', '22 sh /sd/pattern-context.sh', 0, False),
            ('live native pattern', '22 /sd/pcm4-render-test', 0, False),
            ('live automatic', '22 sh /mnt/app/root/pcm4-projection/supervisor.sh', 0, False),
            ('query warning', 'permission denied', 0, False),
            ('truncated record', '22', 0, False),
        ]
        for label,extra,status,accepted in cases:
            with self.subTest(label=label):
                lock=state/'worker.lock'
                if lock.exists():shutil.rmtree(lock)
                for old in state.glob('stale-worker-*'):shutil.rmtree(old)
                lock.mkdir();(lock/'pid').write_text('424242\n')
                (lock/'evidence').write_text('preserve me')
                pidin.write_text('#!/bin/sh\necho "pid Arguments"\necho "1 procnto"\necho "$PPID sh dispatch.sh stage4"\n'+('echo "'+extra+'"\n' if extra else '')+'exit '+str(status)+'\n')
                result=subprocess.run(['sh',str(script),'stage4'],cwd=project,env=env,capture_output=True,text=True,timeout=5)
                self.assertEqual(result.returncode,0 if accepted else 2,result.stdout+result.stderr)
                archives=list(state.glob('stale-worker-*'))
                self.assertEqual(len(archives),int(accepted))
                evidence=archives[0] if accepted else lock
                self.assertEqual((evidence/'pid').read_text(),'424242\n')
                self.assertEqual((evidence/'evidence').read_text(),'preserve me')
                self.assertEqual('Worker requested' in result.stdout,accepted)
        # Empty, header-only and snapshots missing the calling shell fail closed.
        for output in ['', 'pid Arguments', 'pid Arguments\n1 procnto']:
            pidin.write_text('#!/bin/sh\ncat <<EOF\n'+output+'\nEOF\n')
            result=subprocess.run(['sh',str(script),'stage4'],cwd=project,env=env,capture_output=True,text=True,timeout=5)
            self.assertEqual(result.returncode,2,result.stdout+result.stderr)
            self.assertTrue((state/'worker.lock/pid').exists())

    def test_worker_stop_and_failed_action_release_locks(self):
        self.prepare(self.sd, self.kit, self.integration)
        project = self.sd/'pcm4-tests'
        state = project/'state'
        state.mkdir()
        app = self.root/'app'
        app.mkdir()
        control = app/'control.sh'
        control.write_text('#!/bin/sh\ncase "$1" in\n renderer) exec sh "'+str(app/'render.sh')+'" ;;\n disable) : > "'+str(app/'disabled')+'" ;;\nesac\n')
        (app/'render.sh').write_text('#!/bin/sh\ntrap \'echo closed > "'+str(app/'closed')+'"; exit 0\' TERM\n: > "'+str(app/'started')+'"\nwhile :; do sleep 0.1; done\n')
        (app/'enabled').touch()
        # HMI declaration is exercised separately by pattern/context and JVM
        # tests; this fixture isolates supervisor/maintenance lifecycle.
        (project/'pattern-context.sh').write_text('#!/bin/sh\n[ "$1" = --check-integrated ]\n')
        for name in ('action.sh', 'dispatch.sh'):
            path = project/name
            source = path.read_text().replace('/net/mmx/fs/sda0/pcm4-tests', str(project))
            if name == 'action.sh':
                # Historical pdksh reports failure when unsetting an absent
                # variable; set -e must not abort on this environment cleanup.
                source = source.replace('set -eu', 'unset() { return 1; }\nset -eu', 1)
            source = source.replace('/mnt/app/root/pcm4-projection', str(app))
            source = source.replace('/mnt/app/root/pcm4-backup-', str(self.root/'backup-'))
            source = source.replace('/tmp/pcm4-', str(app/'pcm4-'))
            source = source.replace('[ "$(uname -s)" = QNX ]', '[ 1 = 1 ]')
            source = source.replace('mount -uw /mnt/app', ':').replace('mount -ur /mnt/app', ':')
            source = source.replace('sleep 1', 'sleep 0.02')
            source = source.replace('/tmp/pcm4-cluster-disable', str(app/'disable-marker'))
            path.write_text(source)
        def run(action):
            return subprocess.run(['sh', str(project/'action.sh'), '--mmx', action], capture_output=True, text=True, timeout=6)
        # A local MMX entry should work without an installed `on` command.
        local = subprocess.run(['sh', str(project/'action.sh'), 'stage0'], capture_output=True, text=True, timeout=6)
        self.assertEqual(local.returncode, 0, local.stdout+local.stderr)
        # A review rejection must release the menu lock and launch nothing.
        self.assertNotEqual(run('stage4').returncode, 0)
        self.assertNotEqual(run('stage5-enable').returncode, 0)
        self.assertFalse((state/'action.lock').exists())
        self.assertFalse((state/'worker.lock').exists())
        (project/'stage2-reviewed').touch()
        render=app/'render.sh';working=render.read_text()
        render.write_text('#!/bin/sh\nexit 23\n')
        # Do not shorten the parent startup observation in this failure case.
        dispatch=project/'dispatch.sh';quick=dispatch.read_text()
        dispatch.write_text(quick.replace('launched=$!\n    sleep 0.02','launched=$!\n    sleep 1'))
        failed=run('stage4')
        self.assertEqual(failed.returncode,2,failed.stdout+failed.stderr)
        self.assertIn('Worker exited during startup',failed.stdout)
        self.assertIn('Worker finished: exit=23',failed.stdout)
        self.assertFalse((state/'worker.lock').exists())
        dispatch.write_text(quick);render.write_text(working)
        self.assertEqual(run('stage4').returncode, 0)
        for _ in range(50):
            if (app/'started').exists(): break
            time.sleep(.05)
        self.assertTrue((app/'started').exists())
        self.assertNotEqual(run('stage4').returncode, 0)
        # Restore should request graceful stop, wait, then invoke guarded recovery.
        backup=self.root/'backup-test';backup.mkdir()
        (state/'backup-path').write_text(str(backup)+'\n')
        self.assertEqual(run('restore-stage4').returncode,0)
        self.assertFalse((state/'backup-path').exists())
        self.assertEqual(run('stop').returncode, 0)
        for _ in range(70):
            if not (state/'worker.lock').exists(): break
            time.sleep(.05)
        self.assertFalse((state/'worker.lock').exists())
        self.assertTrue((app/'closed').exists())
        self.assertTrue((app/'disabled').exists())
        self.assertTrue(list((project/'logs').glob('*worker.txt')))
        # Stage5 restore waits for a cooperative automatic supervisor as well.
        (state/'backup-path').write_text(str(backup)+'\n')
        auto_lock=app/'pcm4-renderer-supervisor.lock'
        auto_stop=app/'pcm4-renderer-stop'
        auto_stop.unlink(missing_ok=True)
        auto_lock.touch()
        auto=subprocess.Popen(['sh','-c','while [ ! -f "$1" ]; do sleep 0.05; done; rm -f "$2"','test',str(auto_stop),str(auto_lock)])
        try:
            self.assertEqual(run('restore-stage5').returncode,0)
            self.assertEqual(auto.wait(timeout=3),0)
            self.assertFalse(auto_lock.exists())
        finally:
            if auto.poll() is None:auto.terminate();auto.wait(timeout=3)
        # A non-cooperating/stale supervisor times out before restore publication.
        calls=self.root/'restore-calls'
        (project/'integration/install.sh').write_text('#!/bin/sh\nprintf "%s\\n" "$1" >> "'+str(calls)+'"\n')
        (state/'backup-path').write_text(str(backup)+'\n')
        auto_lock.touch()
        self.assertNotEqual(run('restore-stage5').returncode,0)
        self.assertEqual(calls.read_text().splitlines(),['--check-restore'])
        self.assertTrue((state/'backup-path').exists())
        auto_lock.unlink()
        # Failed preflight/installation without any snapshot must not leave a
        # bogus active receipt that prevents retry or points Restore nowhere.
        (state/'backup-path').unlink()
        (project/'integration/install.sh').write_text('#!/bin/sh\nexit 9\n')
        self.assertEqual(run('install').returncode,9)
        self.assertFalse((state/'backup-path').exists())
        self.assertFalse((state/'pending-backup-path').exists())

    def test_live_cluster_view_persists_without_stopping_renderer(self):
        self.prepare(self.sd,self.kit,self.integration,approved=True)
        project=self.sd/'pcm4-tests'
        menu=(project/'pcm4-menu.esd').read_text()
        self.assertIn('screen PCM4_Cluster_View PCM4_tests',menu)
        self.assertIn('pcm4-cluster-card.sh',menu)
        self.assertIn('pcm4-cluster-map.sh',menu)
        self.assertIn('pcm4-cluster-instruction.sh',menu)
        self.assertIn('screen PCM4_Turn_Card PCM4_tests',menu)
        for action in ['cluster-speed-on','cluster-speed-off','cluster-eta-on','cluster-eta-off',
                       'cluster-turn-left','cluster-turn-top','cluster-turn-right','cluster-turn-auto']:
            self.assertIn('pcm4-'+action+'.sh',menu)
            self.assertTrue((self.sd/'esd/scripts'/('pcm4-'+action+'.sh')).is_file())
        app=self.root/'app';app.mkdir()
        (app/'libpcm4-carplay.so').touch()
        control=app/'control.sh'
        control.write_text((ROOT/'integration/control.sh').read_text().replace('/mnt/app/root/pcm4-projection',str(app)))
        script=project/'dispatch.sh'
        script.write_text(script.read_text().replace('/mnt/app/root/pcm4-projection',str(app)))
        (project/'state/worker.lock').mkdir(parents=True)
        (project/'integration/manifest').write_text('hook|'+str(app/'libpcm4-carplay.so')+'|755|expected|NEW\n')
        shim=self.root/'shim';shim.mkdir();mounts=self.root/'mounts'
        (shim/'mount').write_text('#!/bin/sh\necho "$*" >> "'+str(mounts)+'"\n')
        (shim/'sync').write_text('#!/bin/sh\nexit 0\n')
        for path in shim.iterdir():path.chmod(0o755)
        env=dict(os.environ,PATH=str(shim)+':'+os.environ['PATH'])
        def run(action):
            return subprocess.run(['sh',str(script),action],cwd=project,env=env,capture_output=True,text=True)
        result=run('cluster-map');self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertEqual((app/'cluster-view').read_text(),'map-only\n')
        self.assertTrue((project/'state/worker.lock').exists())
        result=run('cluster-card');self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertEqual((app/'cluster-view').read_text(),'map-card\n')
        self.assertEqual(mounts.read_text().splitlines(),['-uw /mnt/app','-ur /mnt/app']*2)
        # A mismatched installed release cannot save a config it cannot read.
        (project/'integration/pcm4-verify').write_text('#!/bin/sh\nexit 1\n')
        self.assertEqual(run('cluster-map').returncode,2)
        self.assertEqual((app/'cluster-view').read_text(),'map-card\n')
        self.assertEqual(len(mounts.read_text().splitlines()),4)
        (project/'integration/pcm4-verify').write_text('#!/bin/sh\nexit 0\n')
        result=run('cluster-instruction');self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertEqual((app/'cluster-view').read_text(),'card-only\n')
        self.assertEqual(mounts.read_text().splitlines()[-2:],['-uw /mnt/app','-ur /mnt/app'])
        expected={}
        for action,setting,value in [('cluster-speed-on','speed-limit','on'),('cluster-eta-on','arrival-info','on'),
                                    ('cluster-turn-left','turn-card-placement','left'),
                                    ('cluster-turn-top','turn-card-placement','top'),
                                    ('cluster-turn-right','turn-card-placement','right'),
                                    ('cluster-speed-off','speed-limit','off'),('cluster-eta-off','arrival-info','off'),
                                    ('cluster-turn-auto','turn-card-placement','auto')]:
            result=run(action);self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            expected[setting]=value+'\n'
            for key,text in expected.items():self.assertEqual((app/key).read_text(),text)
            self.assertEqual((app/'cluster-view').read_text(),'card-only\n')
            self.assertTrue((project/'state/worker.lock').exists())
            self.assertEqual(mounts.read_text().splitlines()[-2:],['-uw /mnt/app','-ur /mnt/app'])
        # A failing writer still remounts app read-only and reports failure.
        (project/'integration/pcm4-verify').write_text('#!/bin/sh\nexit 0\n')
        control.write_text('#!/bin/sh\nexit 9\n')
        self.assertEqual(run('cluster-map').returncode,9)
        self.assertEqual(mounts.read_text().splitlines()[-2:],['-uw /mnt/app','-ur /mnt/app'])
        self.assertEqual((app/'cluster-view').read_text(),'card-only\n')

if __name__ == '__main__': unittest.main()
