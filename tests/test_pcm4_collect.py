"""Collector must preserve separate query output and fail on empty/failed queries.
The actual loader helper is tested separately in the Linux/QNX build environment.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
ROOT=Path(__file__).resolve().parents[1]
class CollectTests(unittest.TestCase):
    def test_query_results_and_incomplete_output(self):
        with tempfile.TemporaryDirectory() as temp:
            root=Path(temp);(root/'bin').mkdir()
            (root/'bin/diag-stdio.so').touch() # Script-control test, not a loader test.
            dmdt=root/'dmdt'
            dmdt.write_text('''#!/bin/sh
[ "${PCM4_TEST_EMPTY-}" != "$1" ] || exit 0
[ "${PCM4_TEST_FAIL-}" != "$1" ] || { echo query-failed >&2;exit 7; }
echo "query:$1"
''');dmdt.chmod(0o755)
            source=(ROOT/'controlled-test/collect.sh').read_text()
            source=source.replace('[ "$(uname -s)" = QNX ]','[ 1 = 1 ]').replace('/eso/bin/apps/dmdt',str(dmdt))
            source=source.replace('mount >', ': >').replace('df "$path"', ':').replace('ls -ld / /tmp /dev/shmem /mnt/app /mnt/app/root /mnt/system /fs/sda0', ':')
            source=source.replace('/armle/lib /armle/usr/lib /lib /usr/lib /eso/lib /mnt/app/armle/lib /mnt/app/eso/lib',str(root/'missing-libraries'))
            script=root/'collect.sh';script.write_text(source)
            for label,env,status in [('complete',{},0),('empty',{'PCM4_TEST_EMPTY':'gs'},2),('failed',{'PCM4_TEST_FAIL':'gd'},2)]:
                out=root/label
                p=subprocess.run(['sh',str(script),str(out)],env=dict(os.environ,**env),capture_output=True,text=True)
                self.assertEqual(p.returncode,status,p.stdout+p.stderr)
                text=(out/'collection.txt').read_text()
                self.assertIn('QUERY EXIT: gc=0',text)
                self.assertEqual((out/'dmdt-gc.txt').read_text(),'query:gc\n')
                if label=='empty':self.assertIn('QUERY INCOMPLETE: gs produced no stdout',text)
                if label=='failed':self.assertIn('QUERY EXIT: gd=7',text)
                if status:self.assertIn('COLLECTION INCOMPLETE',text)
if __name__=='__main__':unittest.main()
