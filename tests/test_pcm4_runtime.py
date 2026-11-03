"""Actual localhost runtime, synthetic NvSS: readiness/timeout/reconnect/crash cleanup."""
from pathlib import Path
import os
import tempfile
import signal
import socket
import subprocess
import sys
import time

marker = Path('/tmp/pcm4-cluster-ready')
if marker.exists():
    raise SystemExit('Refusing to replace an existing readiness marker')
config = bytes([1,66,0,30,255,225,0,2,0x67,0,1,0,2,0x68,0])
idr = bytes([0,0,0,2,0x65,0xaa])
def message(opcode, body):
    return len(body).to_bytes(4,'little') + bytes([opcode]) + bytes(123) + body
def au(body):
    return b'P4AU'+len(body).to_bytes(4,'little')+body

def await_marker(present):
    until=time.monotonic()+4
    while time.monotonic()<until:
        if marker.exists()==present:
            return
        time.sleep(.02)
    raise AssertionError(f'marker present should be {present}')

def await_record(generation,frames):
    until=time.monotonic()+3
    while time.monotonic()<until:
        try:
            lines=marker.read_text().splitlines()
            if (len(lines)==4 and lines[0]=='PCM4READY2' and lines[3]=='END1'
                and int(lines[1])==p.pid and 0<=time.time()*1000-int(lines[2])<1500):
                return
        except (OSError,ValueError):pass
        time.sleep(.01)
    raise AssertionError('fresh PID/timestamp heartbeat missing')

def await_frames(generation,frames):
    until=time.monotonic()+3
    while time.monotonic()<until:
        try:
            health=Path('/tmp/pcm4-runtime-health.txt').read_text()
            if f'generation={generation}\n' in health and f'decoded_frames={frames}\n' in health:return
        except OSError:pass
        time.sleep(.02)
    raise AssertionError(f'decode count missing: {generation}/{frames}')

p=subprocess.Popen([sys.argv[1], '--enable', str(Path(sys.argv[2]).resolve())])
try:
    for attempt in range(100):
        try:
            client=socket.create_connection(('127.0.0.1',19820),timeout=.2)
            break
        except ConnectionRefusedError:
            if p.poll() is not None:
                raise AssertionError('runtime exited before accept')
            time.sleep(.02)
    else:
        raise AssertionError('listener unavailable')
    with client:
        client.sendall(message(1,config)+message(0,idr))
        await_marker(True)
        await_record(1,1)
        duplicate=subprocess.run([sys.argv[1], '--enable', str(Path(sys.argv[2]).resolve())],timeout=3)
        assert duplicate.returncode==1 and p.poll() is None
        await_record(1,1) # Duplicate must not remove owner readiness
        first_stamp=int(marker.read_text().splitlines()[2])
        first_inode=marker.stat().st_ino
        for frame in range(15):
            client.sendall(message(0,idr))
            time.sleep(.1)
        await_record(1,16)
        assert int(marker.read_text().splitlines()[2])>=first_stamp+1000, 'continuous decoding must renew heartbeat'
        assert marker.stat().st_ino==first_inode, 'heartbeat must retain object identity'
    await_marker(False)
    with socket.create_connection(('127.0.0.1',19820)) as client:
        client.sendall(message(1,config)+message(0,idr))
        await_marker(True)
        await_record(2,1)
        # Exceed both the old1.5s idle cutoff and Java's3s marker TTL.
        # Keep the last picture visible with a live heartbeat and no fake frame.
        time.sleep(4.2);await_record(2,1)
        health=Path('/tmp/pcm4-runtime-health.txt').read_text()
        assert health.endswith('END1\n') and len(health)<2048
        assert 'decoded_frames=1\n' in health and 'ready_published=1\n' in health
        client.sendall(message(0,bytes([0,0,0,2,0x41,0xbb])))
        await_record(2,2)
    await_marker(False)
    with socket.create_connection(('127.0.0.1',19820)) as client:
        annex=b'\0\0\0\1\x67\0\0\0\0\1\x68\0\0\0\0\1\x65\xaa'
        # Larger than the former512000-byte limit, fragmented header/body.
        payload=au(annex+bytes([0x55])*600000)
        client.sendall(payload[:3]);client.sendall(payload[3:11]);client.sendall(payload[11:])
        await_marker(True)
        client.sendall(au(b'\0\0\0\1\x41\xaa')+au(b'\0\0\0\1\x41\xaa'))
        await_frames(3,3)
        await_record(3,3)
    await_marker(False)
    with socket.create_connection(('127.0.0.1',19820)) as client:
        client.sendall(b'P4AU'+(2*1024*1024+4097).to_bytes(4,'little'))
        assert client.recv(1)==b''
        assert not marker.exists()
    with socket.create_connection(('127.0.0.1',19820)) as client:
        client.sendall(message(1,config)+message(0,idr))
        await_marker(True)
        p.send_signal(signal.SIGTERM)
        assert p.wait(timeout=5)==0
        await_marker(False)
    # Like Audi, automatic runtime independently follows the hook owner's
    # lifetime even if its shell supervisor disappeared without cleanup.
    parent=subprocess.Popen([sys.executable,'-c','import time; time.sleep(30)'])
    automatic=subprocess.Popen([sys.argv[1],'--enable',str(Path(sys.argv[2]).resolve()),'--owner-pid',str(parent.pid)])
    try:
        for attempt in range(100):
            try:
                client=socket.create_connection(('127.0.0.1',19820),timeout=.2);break
            except ConnectionRefusedError:
                assert automatic.poll() is None;time.sleep(.02)
        else:raise AssertionError('automatic listener unavailable')
        with client:
            client.sendall(message(1,config)+message(0,idr));await_marker(True)
            parent.terminate();parent.wait(timeout=3)
            assert automatic.wait(timeout=5)==0;await_marker(False)
        assert not Path(str(marker)+'.next').exists()
    finally:
        for child in [automatic,parent]:
            if child.poll() is None:child.terminate();child.wait(timeout=5)
    # Exercise the actual runtime as a grandchild whose supervisor dies.
    with tempfile.TemporaryDirectory() as temp:
        health_path=Path(temp)/'orphan-health'
        wrapper_code="""import os,subprocess,sys,time
p=subprocess.Popen([sys.argv[1],'--enable',sys.argv[2],'--owner-pid',sys.argv[3],'--supervisor-pid',str(os.getpid())])
print(p.pid,flush=True)
p.wait()
"""
        wrapper=subprocess.Popen([sys.executable,'-c',wrapper_code,sys.argv[1],str(Path(sys.argv[2]).resolve()),str(os.getpid())],stdout=subprocess.PIPE,text=True,env=dict(os.environ,PCM4_TEST_RUNTIME_HEALTH=str(health_path)))
        orphan_pid=int(wrapper.stdout.readline())
        try:
            for attempt in range(100):
                try:client=socket.create_connection(('127.0.0.1',19820),timeout=.2);break
                except ConnectionRefusedError:time.sleep(.02)
            else:raise AssertionError('supervised listener unavailable')
            with client:
                client.sendall(message(1,config)+message(0,idr));await_marker(True)
                wrapper.kill();wrapper.wait(timeout=3);await_marker(False)
                until=time.monotonic()+4
                while time.monotonic()<until:
                    if health_path.exists() and 'phase=stopped' in health_path.read_text():break
                    time.sleep(.02)
                else:raise AssertionError('orphan renderer did not clean up')
        finally:
            if wrapper.poll() is None:wrapper.terminate();wrapper.wait(timeout=3)
            wrapper.stdout.close()
    print('PASS: actual runtime follows supervisor death and withdraws readiness; bounded live health snapshot')
    print('PASS: legacy/framed decode,600KB AU, idle hold, truthful heartbeat, same-socket resume, malformed input, owner death, SIGTERM; hang recovery belongs to shell supervision')

finally:
    if p.poll() is None:
        p.terminate()
        p.wait(timeout=5)
