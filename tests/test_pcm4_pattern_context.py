"""Exercise context takeover/readback/restoration failures without vehicle code."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]

MOCK = r'''#!/usr/bin/env python3
import json, os, sys, time
from pathlib import Path
root=Path(__file__).parent
path=root/'model.json'
m=json.loads(path.read_text())
args=sys.argv[1:]
with (root/'calls').open('a') as f: f.write(' '.join(args)+'\n')
command=args[0]
if command=='gs':
    print('displaymanager reports the following system information:')
    for d, terminal, w, h, c in [(0,'main',800,480,m['main']),(1,'2nd_lvds',448,448,m['cluster'])]:
        print('display %s:\n name: display%s\n terminal: %s\n size: %s x %s\n context id: %s' % (d,d,terminal,w,h,c))
elif command=='gc':
    count=1 if m['members'] is None else 2
    if m.get('truncated'): count+=1
    print('displaymanager knows %s contexts:\n ID: flags:\n 72 | 1 | NONE\n ---\n 33 (MAP)' % count)
    if m['members'] is not None:
        print(' 900 | 1 | NONE\n ---')
        for member in m['members']: print(' %s (TEST)' % member)
elif command=='gd':
    print('displaymanager knows %s displayables:\n ID: type:' % (1 if m.get('producer') else 0))
    if m.get('producer'): print(' 60 window 448 x 448')
elif command=='dc':
    if not m.get('bad_declare'): m['members']=[60]
elif command=='sc':
    assert args[1]=='4', 'use Porsche internal display4, not gs vector index1 or main0'
    if args[2]=='900':
        if m.get('select_error'): sys.exit(7)
        if not m.get('ignore_select'): m['cluster']=900
    else:
        if m.get('restore_error'): sys.exit(8)
        m['cluster']=int(args[2])
elif command=='render':
    assert m['cluster']==900 and m['members']==[60]
    if m.get('new_page'): m['cluster']=12
    if m.get('main_change'): m['main']=9
    path.write_text(json.dumps(m))
    (root/'started').touch()
    time.sleep(m.get('render_sleep',0))
    sys.exit(m.get('render_exit',0))
else: sys.exit(9)
path.write_text(json.dumps(m))
'''


class PatternContextTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        for folder in ['logs', 'state', 'controlled/bin']:
            (self.root/folder).mkdir(parents=True)
        (self.root/'stage2-reviewed').touch()
        self.mock=self.root/'mock'
        self.mock.write_text(MOCK)
        self.mock.chmod(0o755)
        helper=self.root/'pcm4tools.exe'
        helper.write_text('#!/bin/sh\necho FIXTURE\n')
        helper.chmod(0o755)
        render=self.root/'controlled/bin/pcm4-render-test'
        render.write_text('#!/bin/sh\nexec "'+str(self.mock)+'" render\n')
        render.chmod(0o755)
        self.script=self.root/'pattern-context.sh'
        source=(ROOT/'gem/pattern-context.sh').read_text()
        source=source.replace('[ "$(uname -s)" = QNX ]','[ 1 = 1 ]')
        source=source.replace('/mnt/app/root/pcm4-projection/enabled',str(self.root/'enabled'))
        source=source.replace('LD_PRELOAD="$capture" /eso/bin/apps/dmdt','"'+str(self.mock)+'"')
        source=source.replace('sleep 1','sleep 0.05').replace('"$count" -lt 10','"$count" -lt 20')
        self.script.write_text(source)

    def model(self, **extra):
        value=dict(main=0,cluster=72,members=None)
        value.update(extra)
        (self.root/'model.json').write_text(json.dumps(value))

    def read(self):
        return json.loads((self.root/'model.json').read_text())

    def run_test(self):
        return subprocess.run(['sh',str(self.script)],cwd=self.root,capture_output=True,text=True,timeout=5)

    def calls(self):
        return (self.root/'calls').read_text().splitlines()

    def test_success_declares_selects_restores_and_allows_receipted_repeat(self):
        self.model()
        for _ in range(2):
            result=self.run_test()
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertEqual(self.read()['cluster'],72)
            self.assertEqual(self.read()['main'],0)
            self.assertIn('Restored cluster context 72',result.stdout)
        calls=self.calls()
        self.assertEqual(calls.count('dc 900 60'),1)
        self.assertEqual(calls.count('sc 4 900'),2)
        self.assertEqual(calls.count('sc 4 72'),2)

    def test_renderer_failure_still_restores(self):
        self.model(render_exit=17)
        result=self.run_test()
        self.assertEqual(result.returncode,17,result.stdout+result.stderr)
        self.assertEqual(self.read()['cluster'],72)

    def test_clock_pid_collision_preserves_prior_evidence(self):
        self.model(members=[60])
        self.script.write_text(self.script.read_text().replace('$$','424242'))
        prior=self.root/'logs/FIXTURE-424242-pattern-context';prior.mkdir()
        (prior/'keep.txt').write_text('old evidence')
        for suffix in ['-1','-2']:
            result=subprocess.run(['sh',str(self.script),'--check-integrated'],cwd=self.root,capture_output=True,text=True,timeout=5)
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            self.assertTrue(Path(str(prior)+suffix).is_dir())
        self.assertEqual((prior/'keep.txt').read_text(),'old evidence')

    def test_integrated_preflight_only_accepts_exact_context_and_never_switches(self):
        for members, expected in [(None,2),([33],2),([60,33],2),([60],0)]:
            with self.subTest(members=members):
                self.model(members=members)
                result=subprocess.run(['sh',str(self.script),'--check-integrated'],cwd=self.root,capture_output=True,text=True,timeout=5)
                self.assertEqual(result.returncode,expected,result.stdout+result.stderr)
                self.assertFalse(any(c.startswith(('sc ','dc ')) for c in self.calls()))

    def test_rejects_collision_existing_producer_and_non_nav_page(self):
        for extra in [dict(members=[33]),dict(members=[60]),dict(producer=True),dict(cluster=12),dict(truncated=True)]:
            with self.subTest(extra=extra):
                self.model(**extra)
                result=self.run_test()
                self.assertNotEqual(result.returncode,0)
                self.assertFalse(any(c.startswith('sc ') for c in self.calls()))
                self.assertNotIn('render',self.calls())

    def test_command_success_without_selection_is_rejected(self):
        self.model(ignore_select=True)
        result=self.run_test()
        self.assertNotEqual(result.returncode,0)
        self.assertNotIn('render',self.calls())

    def test_declaration_failure_is_rejected_before_selection(self):
        self.model(bad_declare=True)
        result=self.run_test()
        self.assertNotEqual(result.returncode,0)
        self.assertNotIn('sc 4 900',self.calls())

    def test_selection_error_still_runs_cleanup(self):
        self.model(select_error=True)
        result=self.run_test()
        self.assertNotEqual(result.returncode,0)
        self.assertEqual(self.read()['cluster'],72)
        self.assertTrue((self.root/'state/last-pattern-result').exists())

    def test_new_page_is_preserved_on_cleanup(self):
        self.model(new_page=True)
        result=self.run_test()
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertEqual(self.read()['cluster'],12)
        self.assertNotIn('sc 4 72',self.calls())

    def test_main_change_fails_but_cluster_restoration_is_attempted(self):
        self.model(main_change=True)
        result=self.run_test()
        self.assertNotEqual(result.returncode,0)
        self.assertEqual(self.read()['cluster'],72)
        self.assertEqual(self.read()['main'],9)

    def test_restore_error_is_reported(self):
        self.model(restore_error=True)
        result=self.run_test()
        self.assertNotEqual(result.returncode,0)
        self.assertEqual(self.read()['cluster'],900)

    def test_watchdog_restores_before_slow_renderer_exits(self):
        self.model(render_sleep=2)
        result=self.run_test()
        self.assertNotEqual(result.returncode,0)
        self.assertEqual(self.read()['cluster'],72)
        log=next((self.root/'logs').glob('*/watchdog.txt')).read_text()
        self.assertIn('watchdog fired',log)
        self.assertIn('Restored cluster context 72',log)

    def test_termination_restores_and_reaps_renderer(self):
        self.model(render_sleep=3)
        process=subprocess.Popen(['sh',str(self.script)],cwd=self.root,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
        try:
            for _ in range(300):
                if (self.root/'started').exists(): break
                time.sleep(0.01)
            self.assertTrue((self.root/'started').exists())
            process.terminate()
            stdout,stderr=process.communicate(timeout=5)
            self.assertEqual(process.returncode,130,stdout+stderr)
            self.assertEqual(self.read()['cluster'],72)
        finally:
            if process.poll() is None: process.kill();process.wait()

if __name__=='__main__': unittest.main()
