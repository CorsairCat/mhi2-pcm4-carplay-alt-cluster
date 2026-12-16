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

    def test_other_firmware_profiles(self):
        for region, label in (('cn-k0816', 'CN K0816 / MU0815'),
                              ('eu-k5126', 'EU K5126_1 / MU1394')):
            with self.subTest(firmware=label):
                library = ROOT / 'private/analysis' / region / 'app50/files/eso/lib/libairplay.so'
                reference = ROOT / 'private' / (region + '-port') / 'firmware.json'
                if not library.is_file() or not reference.is_file():
                    self.skipTest('Owner-supplied regional receiver and reference required')
                digest = json.loads(reference.read_text())['airplay_sha256']
                result = audit(self.source, library, digest)
                self.assertEqual(result['firmware'], label)
                self.assertEqual(len(result['hooks']), 7)
                self.assertEqual(result['crypto_offsets_checked'], 4)

    def test_wrong_firmware(self):
        with self.assertRaisesRegex(ValueError, 'identity'):
            audit(self.source, LIBRARY, '0' * 64)

    def test_missing_receiver_profile(self):
        with self.assertRaisesRegex(ValueError, 'absent from profile table'):
            audit(self.source.replace(self.digest, '0' * 64), LIBRARY, self.digest)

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
