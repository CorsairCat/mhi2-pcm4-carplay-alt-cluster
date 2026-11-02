"""Bounded snapshots and finite collector, including incomplete evidence."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[1]
class HealthTests(unittest.TestCase):
    def test_bounded_replace_and_diagnostic_failure_isolation(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp);source=root/'test.c';binary=root/'test';out=root/'health'
            source.write_text('''#define _POSIX_C_SOURCE 200809L
#include "pcm4_health.h"
#include <assert.h>
#include <string.h>
int main(int argc,char **argv){
 char huge[4096];(void)argc;
 errno=EINTR;pcm4_health_write(argv[1],"phase=working\\ncount=5\\n");assert(errno==EINTR);
 memset(huge,'x',sizeof(huge)-1);huge[sizeof(huge)-1]=0;
 pcm4_health_write(argv[1],huge); /* Oversize must leave previous snapshot. */
 pcm4_health_write("/missing/pcm4/health","phase=ignored\\n");assert(errno==EINTR);return 0;
}
''')
            subprocess.run(['clang','-std=c99','-Wall','-Wextra','-Werror','-Inative',str(source),'-o',str(binary)],check=True,cwd=ROOT)
            out.write_text('old'*100000)
            subprocess.run([str(binary),str(out)],check=True)
            text=out.read_text();self.assertLess(len(text),2048);self.assertIn('phase=working',text);self.assertTrue(text.endswith('END1\n'))
    def test_collector_preserves_missing_and_partial_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp);ram=root/'ram';ram.mkdir();(root/'bin').mkdir();shim=root/'shim';shim.mkdir()
            for name,body in [('uname','echo QNX'),('pidin','echo system-memory-info')]:
                p=shim/name;p.write_text('#!/bin/sh\n'+body+'\n');p.chmod(0o755)
            helper=root/'bin/pcm4tools.exe';helper.write_text('#!/bin/sh\necho 12345\n');helper.chmod(0o755)
            incomplete=ram/'pcm4-runtime-health.txt';incomplete.write_text('PCM4HEALTH1\npid=5\n')
            (ram/'pcm4-cluster-ready.next').write_text('PCM4READY1\n1\n2\n')
            script=root/'health.sh';script.write_text((ROOT/'controlled-test/health.sh').read_text().replace('/tmp/',str(ram)+'/'))
            env=dict(os.environ,PATH=str(shim)+':'+os.defpath);out=root/'result'
            subprocess.run(['sh',str(script),str(out)],env=env,check=True)
            self.assertEqual((out/incomplete.name).read_bytes(),incomplete.read_bytes())
            self.assertIn('ABSENT pcm4-source-health.txt',(out/'status.txt').read_text())
            self.assertTrue((out/'pcm4-cluster-ready.next').exists())
            self.assertNotEqual(subprocess.run(['sh',str(script),str(out)],env=env,capture_output=True).returncode,0)
if __name__=='__main__':unittest.main()
