"""Counter deltas, PID reuse and failure handling with synthetic CPU samples."""
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('perf', ROOT/'tools/analyze_pcm4_performance.py')
perf = importlib.util.module_from_spec(spec)
spec.loader.exec_module(perf)


class PerformanceTests(unittest.TestCase):
    def test_cpu_delta_and_restart(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            for i in range(5):
                (folder/f'{i}-before-ms.txt').write_text(str(1000+2000*i))
                (folder/f'{i}-after-ms.txt').write_text(str(1100+2000*i))
                (folder/f'{i}-cpu.txt').write_text(
                    f'pid|name|start time|utime|stime\n12|runtime|boot|{i*.5}|{i*.1}\n'
                    f'99|restarted|boot{i}|0|0\n')
            data = perf.analyze(folder)
            self.assertEqual(data['intervals'][0]['process_cpu'],
                             [dict(pid=12, name='runtime', cpu_percent_of_one_core=30.0)])
            self.assertEqual(data['gpu_utilization'], 'UNAVAILABLE')
            self.assertEqual(perf.seconds('1:02:03.5'), 3723.5)
            (folder/'4-cpu.txt').write_text('12|runtime|boot|unsupported|0\n')
            with self.assertRaises(ValueError):
                perf.analyze(folder)

    def test_collection_is_finite_and_reports_failure(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root/'bin').mkdir()
            shim = root/'shim'
            shim.mkdir()
            for name, body in {
                'uname': 'echo QNX', 'sleep': 'exit 0',
                'pidin': '[ "${PERF_FAIL-}" != 1 ] || exit 7; echo "12|runtime|boot|1|0"',
            }.items():
                p = shim/name
                p.write_text('#!/bin/sh\n'+body+'\n')
                p.chmod(0o755)
            helper = root/'bin/pcm4tools.exe'
            helper.write_text('#!/bin/sh\necho 1000\n')
            helper.chmod(0o755)
            script = root/'performance.sh'
            script.write_text((ROOT/'controlled-test/performance.sh').read_text())
            env = dict(os.environ, PATH=str(shim)+':'+os.defpath)
            for label, extra, expected in [('ok', {}, 0), ('failed', {'PERF_FAIL': '1'}, 1)]:
                out = root/label
                result = subprocess.run(['sh', str(script), str(out)], env=dict(env, **extra), timeout=5)
                self.assertEqual(result.returncode, expected)
                self.assertEqual(len(list(out.glob('*-cpu.txt'))), 5)
                self.assertIn('GPU utilization: UNAVAILABLE', (out/'status.txt').read_text())
                self.assertIn(f'capture-incomplete={expected}', (out/'status.txt').read_text())
            result = subprocess.run(['sh', str(script), str(root/'ok')], env=env, capture_output=True)
            self.assertNotEqual(result.returncode, 0)  # preserve an existing capture


if __name__ == '__main__':
    unittest.main()
