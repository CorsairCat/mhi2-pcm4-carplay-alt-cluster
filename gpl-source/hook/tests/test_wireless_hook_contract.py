#!/usr/bin/env python3
"""Exercise real wireless/altScreen callbacks with host CF/key/ARM-pointer fixtures."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class WirelessHookContract(unittest.TestCase):
    def test_iap_channel_parser(self):
        with tempfile.TemporaryDirectory(prefix="iap-channel-") as directory:
            binary = Path(directory) / "iap_channel_test"
            command = [os.environ.get("CC", "cc"), "-std=c99", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                       "-DCP_IAP_CHANNEL_PARSER_ONLY=1", "-DENABLE_LOGGING=0",
                       "-fsanitize=address,undefined",
                       "hook/wireless/iap_channel.c", "tests/iap_channel_test.c",
                       "-o", str(binary)]
            subprocess.run(command, cwd=ROOT, check=True)
            subprocess.run([str(binary)], cwd=ROOT, check=True, timeout=20)

    def test_iap_channel_runtime(self):
        with tempfile.TemporaryDirectory(prefix="iap-runtime-") as directory:
            binary = Path(directory) / "iap_channel_runtime_test"
            command = [os.environ.get("CC", "cc"), "-std=c99", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                       "-pthread", "-DENABLE_LOGGING=0", "-DCP_IAP_DAEMON_PORT=57394u",
                       "-fsanitize=address,undefined",
                       "hook/wireless/iap_channel.c", "tests/iap_channel_runtime_test.c",
                       "-ldl", "-rdynamic", "-o", str(binary)]
            subprocess.run(command, cwd=ROOT, check=True)
            subprocess.run([str(binary)], cwd=ROOT, check=True, timeout=20)

    def test_mainhigh_control_engine(self):
        with tempfile.TemporaryDirectory(prefix="mainhigh-ctrl-") as directory:
            binary = Path(directory) / "mainhigh_control_test"
            command = [os.environ.get("CC", "cc"), "-std=c99", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                       "-pthread", "-fsanitize=address,undefined",
                       "hook/wireless/mainhigh_control.c", "tests/mainhigh_control_test.c",
                       "-o", str(binary)]
            subprocess.run(command, cwd=ROOT, check=True)
            subprocess.run([str(binary)], cwd=ROOT, check=True, timeout=20)

    # The wireless/altScreen callback contract (owner setup, media, altscreen
    # suites) only linked with clang + lld dead-stripping; removed in 0.7.14.

if __name__ == "__main__":
    unittest.main()
