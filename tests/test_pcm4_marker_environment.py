"""Link and run projection mocks with mkdir and rename deliberately unavailable.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]

class MarkerEnvironmentTests(unittest.TestCase):
    def test_no_directory_or_rename_dependency(self):
        with tempfile.TemporaryDirectory() as directory:
            work=Path(directory)
            flags=['-std=c99','-Wall','-Wextra','-Werror','-fsanitize=address,undefined']
            sources=['native/pcm4_mu1476_display.c','native/pcm4_aux_stream.c',
                     'native/pcm4_handover.c','native/pcm4_projection.c',
                     'native/pcm4_screen_receiver.c','native/pcm4_ready.c',
                     'native/pcm4_crypto.c','tests/test_pcm4_projection.c']
            binary=work/'test'
            subprocess.run(['clang',*flags,'-D_DEFAULT_SOURCE','-DPCM4_HOST_TEST',
                            '-Drename=pcm4_forbidden_rename','-Dmkdir=pcm4_forbidden_mkdir',
                            '-Inative',*sources,'-o',str(binary)],cwd=ROOT,check=True)
            passed=subprocess.run([str(binary)],capture_output=True,text=True)
            self.assertEqual(passed.returncode,0,passed.stdout+passed.stderr)
            self.assertIn('flat RAM marker',passed.stdout)

if __name__=='__main__':unittest.main()
