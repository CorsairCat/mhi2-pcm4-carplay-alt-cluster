"""Real five-second assembly deadlines; real renderer, synthetic decoder only."""
from pathlib import Path
import os
import socket
import subprocess
import sys
import tempfile
import time

slots = [Path('/tmp/pcm4-cluster-ready'), Path('/tmp/pcm4-cluster-ready.next')]
if any(x.exists() for x in slots):
    raise SystemExit('Refusing existing readiness markers')
idr = b'\0\0\0\1\x67\0\0\0\0\1\x68\0\0\0\0\1\x65\xaa'
delta = b'\0\0\0\1\x41\xaa'


def frame(data):
    return b'P4AU' + len(data).to_bytes(4, 'little') + data


def message(kind, data):
    return len(data).to_bytes(4, 'little') + bytes([kind]) + bytes(123) + data


def until(check, label, seconds=4):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if check():
            return
        time.sleep(.02)
    raise AssertionError(label)


with tempfile.TemporaryDirectory() as temp:
    events = Path(temp) / 'events'
    p = subprocess.Popen([sys.argv[1], '--enable', str(Path(sys.argv[2]).resolve())],
                         env=dict(os.environ, PCM4_MOCK_EVENTS=str(events)))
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

    def count(event):
        return events.read_text().splitlines().count(event) if events.exists() else 0

    def ready():
        return any(x.exists() for x in slots)

    def expect_timeout(c, started):
        c.settimeout(7)
        assert c.recv(1) == b'', 'expired transport must be closed'
        elapsed = time.monotonic() - started
        assert 4.7 <= elapsed < 6.5, elapsed
        assert p.poll() is None, 'assembly timeout must not restart renderer'

    try:
        # Quiet gaps after complete packets remain valid beyond the deadline.
        c = connect()
        c.sendall(frame(idr))
        until(ready, 'initial frame')
        time.sleep(5.5)
        assert ready() and count('decode') == 1
        c.sendall(frame(delta))
        until(lambda: count('decode') == 2, 'quiet connection still usable')
        # Partial header times out, then grace keeps exactly the previous image.
        start = time.monotonic()
        c.sendall(b'P4')
        expect_timeout(c, start)
        assert ready() and count('decode') == 2 and count('close') == 0
        c.close()
        c = connect()
        c.sendall(frame(idr))
        until(lambda: count('decode') == 3, 'keyframe recovery after partial header')
        # Complete header with zero body bytes must also time out.
        start = time.monotonic()
        c.sendall(frame(delta)[:8])
        expect_timeout(c, start)
        assert ready() and count('decode') == 3
        c.close()
        c = connect()
        c.sendall(frame(idr))
        until(lambda: count('decode') == 4, 'recovery after absent body')
        # Body trickle does not extend the original assembly deadline.
        start = time.monotonic()
        wire = frame(delta)
        c.sendall(wire[:9])
        time.sleep(2)
        c.sendall(wire[9:10])
        expect_timeout(c, start)
        assert ready() and count('decode') == 4 and count('open') == 1
        c.close()
        c = connect()
        c.sendall(frame(idr))
        until(lambda: count('decode') == 5, 'recovery after body trickle')
        # A partial frame completed within five seconds must decode normally.
        # Also test fresh timer state for an additional frame in the same recv.
        c.sendall(frame(delta) + frame(delta)[:9])
        until(lambda: count('decode') == 6, 'coalesced complete frame')
        time.sleep(2)
        c.sendall(frame(delta)[9:])
        until(lambda: count('decode') == 7, 'partial completed before deadline')
        c.close()
        until(lambda: not ready(), 'reconnect grace expired')
        # The legacy parser must time out partial packets without mixing timer
        # state across a coalesced config and completed frame.
        config = bytes([1, 66, 0, 30, 255, 225, 0, 2, 0x67, 0, 1, 0, 2, 0x68, 0])
        legacy_idr = bytes([0, 0, 0, 2, 0x65, 0xaa])
        c = connect()
        c.sendall(message(1, config) + message(0, legacy_idr))
        until(ready, 'legacy complete messages')
        start = time.monotonic()
        c.sendall(message(0, legacy_idr)[:-1])
        expect_timeout(c, start)
        until(lambda: not ready(), 'legacy timeout releases')
        c.close()
        assert count('decode') == 8
        print('PASS: real 5s partial header/body/absent-body deadlines, no trickle reset, '
              'quiet complete-frame gap survives, in-time and coalesced frames decode, '
              'framed timeout retains surface and re-primes without process restart, '
              'legacy parser deadline and clean timeout release')
    finally:
        for c in clients:
            c.close()
        if p.poll() is None:
            p.terminate()
            p.wait(timeout=5)
