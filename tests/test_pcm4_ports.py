"""Real socket conflicts and the SD helper's conservative preflight gate."""
import pathlib
import socket
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


class PortsTests(unittest.TestCase):
    def test_real_conflicts_and_release(self):
        with tempfile.TemporaryDirectory() as directory:
            helper = pathlib.Path(directory) / 'pcm4tools'
            subprocess.run(['cc', '-std=c99', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined',
                            str(ROOT/'native/pcm4_shell_tools.c'), '-o', str(helper)], check=True)
            held = []
            try:
                for port in (6000, 7001, 7100, 6200):
                    sock = socket.socket(socket.AF_INET6, socket.SOCK_STREAM)
                    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                    sock.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 0)
                    sock.bind(('::', port))
                    sock.listen(1)
                    held.append(sock)
                result = subprocess.run([str(helper), 'ports-require-free'], capture_output=True, text=True)
                self.assertEqual(result.returncode, 2, result.stdout+result.stderr)
                self.assertIn('TCP 6000 IPv6-dualstack IN-USE', result.stdout)
                self.assertIn('TCP 7001 IPv4 IN-USE', result.stdout)
                self.assertIn('TCP 7100 IPv6-dualstack IN-USE', result.stdout)
                self.assertIn('TCP 6200 IPv4 IN-USE', result.stdout)
                self.assertIn('TCP 6031 POLICY-NOT-ALLOWED (not probed)', result.stdout)
                self.assertIn('TCP 65502 POLICY-NOT-ALLOWED (not probed)', result.stdout)
                quick = subprocess.run([str(helper), 'ports-quick-require-free'], capture_output=True, text=True)
                self.assertEqual(quick.returncode, 2, quick.stdout+quick.stderr)
                self.assertEqual(sum(line.startswith('TCP ') for line in quick.stdout.splitlines()), 8)
                for port in (6000, 7001, 7100, 6200):
                    self.assertIn('TCP '+str(port)+' IPv6-dualstack IN-USE', quick.stdout)
                self.assertNotIn('TCP 5000 ', quick.stdout)
                # Diagnostics must not close or replace an existing service socket.
                self.assertEqual(held[0].getsockname()[1], 6000)
                held.pop().close()
                result = subprocess.run([str(helper), 'ports-require-free'], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
                quick = subprocess.run([str(helper), 'ports-quick-require-free'], capture_output=True, text=True)
                self.assertEqual(quick.returncode, 0, quick.stdout+quick.stderr)
                # Helper must release every probe reservation before returning.
                again = socket.socket(socket.AF_INET6, socket.SOCK_STREAM)
                try:
                    again.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                    again.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 0)
                    again.bind(('::', 6200))
                finally:
                    again.close()
            finally:
                for sock in held:
                    sock.close()

    def test_routine_script_skips_full_diagnostics_and_preserves_gate(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            controlled = root/'controlled'
            controlled.mkdir()
            script = controlled/'ports.sh'
            script.write_bytes((ROOT/'controlled-test/ports.sh').read_bytes())
            helper = root/'pcm4tools.exe'
            helper.write_text('#!/bin/sh\necho "helper:$1"\n[ "$1" != ports-quick-require-free ] || exit 2\n')
            helper.chmod(0o755)
            for mode, status, argument in [('ports', 0, 'ports-quick'),
                                           ('ports-require-free', 2, 'ports-quick-require-free')]:
                result = subprocess.run(['sh', str(script), mode], capture_output=True, text=True)
                self.assertEqual(result.returncode, status, result.stdout+result.stderr)
                self.assertEqual(result.stdout, 'helper:'+argument+'\n')


if __name__ == '__main__':
    unittest.main()
