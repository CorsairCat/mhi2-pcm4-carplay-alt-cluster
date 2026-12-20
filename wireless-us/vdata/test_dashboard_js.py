#!/usr/bin/env python3
"""Checks the dashboard's pure-JS SHA-256/HMAC against Python and the embedded header.

    python3 -I test_dashboard_js.py [NODE]
"""
import hashlib
import hmac
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_dashboard  # noqa: E402

page = open(os.path.join(HERE, "dashboard.html"), encoding="utf-8").read()
assert open(os.path.join(HERE, "pcm4_vdata_dashboard.h"), encoding="utf-8").read() == gen_dashboard.render(), \
    "pcm4_vdata_dashboard.h is out of date"
js = re.search(r"<script>(.*)</script>", page, re.S).group(1).replace("start();\n", "")
cases = [b"", b"abc", b"a" * 55, b"a" * 56, b"a" * 64, b"a" * 200]
js += "var te=new TextEncoder();\n"
for c in cases:
    js += "console.log(hex(sha256(unhex('%s'))));\n" % c.hex()
key, msg = bytes(range(32)), b"PVD1" + bytes(range(100, 132))
js += "console.log(hex(hmac(unhex('%s'),unhex('%s'))));\n" % (key.hex(), msg.hex())
out = subprocess.run([sys.argv[1] if len(sys.argv) > 1 else "node", "-e", "var document={},localStorage={};" + js],
                     capture_output=True, text=True, check=True).stdout.split()
expected = [hashlib.sha256(c).hexdigest() for c in cases] + [hmac.new(key, msg, hashlib.sha256).hexdigest()]
assert out == expected, (out, expected)
print("dashboard JS PASS: SHA-256 x%d, HMAC, embedded header current" % len(cases))
