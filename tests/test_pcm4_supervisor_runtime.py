"""End-to-end native supervisor and actual runtime with a synthetic decoder."""
import os
from pathlib import Path
import signal
import socket
import subprocess
import sys
import tempfile
import time
runtime,library,supervisor=map(lambda p:str(Path(p).resolve()),sys.argv[1:])
marker=Path('/tmp/pcm4-cluster-ready')
if marker.exists():raise SystemExit('Existing readiness marker; refusing test')
def until(check,description):
    end=time.monotonic()+6
    while time.monotonic()<end:
        if check():return
        time.sleep(.02)
    raise AssertionError(description)
def connect():
    end=time.monotonic()+6
    while time.monotonic()<end:
        try:return socket.create_connection(('127.0.0.1',19820),timeout=.2)
        except ConnectionRefusedError:time.sleep(.02)
    raise AssertionError('No renderer listener')
def send_frame(client):
    data=b'\0\0\0\1\x67\0\0\0\0\1\x68\0\0\0\0\1\x65\xaa'
    client.sendall(b'P4AU'+len(data).to_bytes(4,'little')+data)
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp);app=root/'app';app.mkdir();ram=root/'ram';ram.mkdir()
    for flag in ['enabled','autostart']:(app/flag).touch()
    wrapper=app/'pcm4-projection-runtime'
    # Shell script is only a host adapter for the synthetic library path.
    # Arguments/parent identity and the actual runtime implementation are retained.
    import shlex
    wrapper.write_text('#!/bin/sh\nshift 2\nexec '+shlex.quote(runtime)+' --enable '+shlex.quote(library)+' "$@"\n');wrapper.chmod(0o755)
    with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as s:
        s.bind(('127.0.0.1',0));port=s.getsockname()[1]
    env=dict(os.environ,PCM4_TEST_BASE=str(app),PCM4_TEST_RAM=str(ram),PCM4_TEST_GUARD_PORT=str(port),PCM4_TEST_WATCHDOG_MS='700',PCM4_TEST_WATCHDOG_FAULT=str(root/'fault'),PCM4_TEST_RUNTIME_HEALTH=str(root/'runtime-health'))
    processes=[]
    try:
        p=subprocess.Popen([supervisor,str(os.getpid())],env=env);processes.append(p)
        with connect() as client:
            send_frame(client);until(marker.exists,'initial readiness')
            p.kill();p.wait(timeout=3)
            until(lambda:not marker.exists(),'orphan readiness withdrawal')
            until(lambda:(root/'runtime-health').exists() and 'phase=stopped' in (root/'runtime-health').read_text(),'orphan cleanup')
        q=subprocess.Popen([supervisor,str(os.getpid())],env=env);processes.append(q)
        with connect() as client:
            send_frame(client);until(marker.exists,'replacement readiness')
            assert (ram/'pcm4-supervisor-budget').read_text()==f'PCM4BUDGET1 {os.getpid()} 2\n'
            (ram/'pcm4-renderer-stop').touch();assert q.wait(timeout=5)==0
            until(lambda:not marker.exists(),'stop readiness withdrawal')
        # Third launch may fault once; supervisor restart must not regain budget.
        (ram/'pcm4-renderer-stop').unlink()
        r=subprocess.Popen([supervisor,str(os.getpid())],env=dict(env,PCM4_MOCK_DECODE_HANG='1'));processes.append(r)
        with connect() as client:
            send_frame(client);assert r.wait(timeout=5)==1
        assert 'exit=70' in (root/'fault').read_text()
        assert subprocess.run([supervisor,str(os.getpid())],env=env,timeout=4).returncode==1
        assert (ram/'pcm4-supervisor-budget').read_text()==f'PCM4BUDGET1 {os.getpid()} 3\n'
        print('PASS: actual supervisor/runtime SIGKILL handoff, valid video recovery, stop, decoder-hang restart limit and persistent budget')
    finally:
        for p in processes:
            if p.poll() is None:p.terminate();p.wait(timeout=5)
