"""Reject plausible unsafe port declarations against the supplied offline ELF."""
import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from validate_pcm4_hooks import audit

LIBRARY = ROOT / 'private/analysis/mu1476-aio-app50/files/eso/lib/libairplay.so'


@unittest.skipUnless(LIBRARY.is_file(), 'Owner-supplied receiver required')
class HookAuditTests(unittest.TestCase):
    def setUp(self):
        self.source = (ROOT / 'native/pcm4_airplay_hook.c').read_text()
        self.digest = json.loads((ROOT / 'profiles/pcm4-mu1476-display.json').read_text())['airplay_sha256']

    def test_current_declarations(self):
        self.assertTrue(audit(self.source, LIBRARY, self.digest)['static_gate_passes'])

    def test_wrong_firmware(self):
        with self.assertRaisesRegex(ValueError, 'identity'):
            audit(self.source, LIBRARY, '0' * 64)

    def test_pc_relative_prologue(self):
        with self.assertRaisesRegex(ValueError, 'Unreviewed'):
            audit(self.source.replace('0xe28050bc', '0xe59f0000'), LIBRARY, self.digest)

    def test_wrong_hook_offset(self):
        with self.assertRaisesRegex(ValueError, 'offset'):
            audit(self.source.replace('0x25ab4', '0x25ab8'), LIBRARY, self.digest)

    def test_wrong_crypto_offset(self):
        with self.assertRaisesRegex(ValueError, 'Crypto symbol'):
            audit(self.source.replace('0x2a2fc', '0x2a300'), LIBRARY, self.digest)

    def test_missing_api(self):
        with self.assertRaisesRegex(ValueError, 'API export'):
            audit(self.source.replace('LOAD(cf.string,"CFStringCreateWithCString")',
                                     'LOAD(cf.string,"AbsentFunction")'), LIBRARY, self.digest)


if __name__ == '__main__':
    unittest.main()
