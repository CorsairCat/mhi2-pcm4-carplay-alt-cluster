"""Production-timing reconnect tests against the actual renderer and mock NvSS."""
from pathlib import Path
import os
import socket
import subprocess
import sys
import tempfile
import time

marker = Path('/tmp/pcm4-cluster-ready')
slots = [marker, Path(str(marker) + '.next')]
if any(p.exists() for p in slots):
    raise SystemExit('Refusing existing readiness markers')
idr = b'\0\0\0\1\x67\0\0\0\0\1\x68\0\0\0\0\1\x65\xaa'
delta = b'\0\0\0\1\x41\xaa'


def frame(body):
    return b'P4AU' + len(body).to_bytes(4, 'little') + body


def ready():
    return any(p.exists() for p in slots)


def until(check, label, seconds=4):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if check():
            return
        time.sleep(.02)
    raise AssertionError(label)


def held(seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        assert ready(), 'readiness withdrawn during reconnect grace'
        time.sleep(.02)


with tempfile.TemporaryDirectory() as temp:
    events = Path(temp) / 'events'
    health = Path(temp) / 'health'
    env = dict(os.environ, PCM4_MOCK_EVENTS=str(events),
               PCM4_TEST_RUNTIME_HEALTH=str(health))
    p = subprocess.Popen([sys.argv[1], '--enable', str(Path(sys.argv[2]).resolve())], env=env)
    clients = []

    def connect():
        end = time.monotonic() + 4
        while True:
            try:
                c = socket.create_connection(('127.0.0.1', 19820), timeout=.2)
                clients.append(c)
                return c
            except ConnectionRefusedError:
                assert p.poll() is None and time.monotonic() < end
                time.sleep(.02)

    def count(name):
        return events.read_text().splitlines().count(name) if events.exists() else 0

    try:
        c = connect()
        c.sendall(frame(idr))
        until(ready, 'initial decode')
        assert count('open') == count('decode') == 1
        # Incomplete AU is discarded at EOF; no partial bytes reach NvSS.
        c.sendall(frame(delta)[:-2])
        c.close()
        held(.8)
        c = connect()
        c.sendall(frame(delta))  # must wait for a new independently decodable frame
        held(.3)
        assert count('decode') == 1 and count('close') == 0
        c.sendall(frame(idr))
        until(lambda: count('decode') == 2, 'fresh IDR resumes decoding')
        held(3.4)  # successful decoding cancels the original reconnect deadline
        assert count('open') == 1 and count('close') == 0
        assert any(time.time() - x.stat().st_mtime < 1.5 for x in slots if x.exists())
        # Repeated empty/partial connections cannot extend the original deadline.
        start = time.monotonic()
        c.close()
        held(.6)
        c = connect()
        c.sendall(b'P4')
        held(.6)
        c.close()
        c = connect()
        c.sendall(frame(delta)[:10])
        held(.5)
        until(lambda: not ready(), 'bounded reconnect expiry')
        assert 2.7 <= time.monotonic() - start < 4.2
        assert count('decode') == 2 and count('close') == 1
        c.close()
        # Expiry permits a clean new session, but malformed input is not hidden
        # behind a reconnect grace period.
        c = connect()
        c.sendall(frame(idr))
        until(ready, 'new session after expiry')
        c.close()
        held(.3)
        c = connect()
        c.sendall(b'P4AU' + (2 * 1024 * 1024 + 4097).to_bytes(4, 'little'))
        until(lambda: not ready(), 'malformed length releases immediately', seconds=1)
        c.close()
        # Explicit stop bypasses the reconnect window.
        c = connect()
        c.sendall(frame(idr))
        until(ready, 'final session')
        c.close()
        held(.3)
        p.terminate()
        assert p.wait(timeout=2) == 0 and not ready()
        print('PASS: reconnect retains surface/heartbeat, partial EOF discarded, delta gated until IDR, '
              'successful resume cancels deadline, repeated/partial reconnects expire in 3s, '
              'malformed input and explicit stop release immediately')
    finally:
        for c in clients:
            c.close()
        if p.poll() is None:
            p.terminate()
            p.wait(timeout=5)
