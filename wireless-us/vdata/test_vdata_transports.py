#!/usr/bin/env python3
"""Host test: pcm4-vdata speaks the same PAIR/HELLO/AUTH/data protocol on TCP, on the
daemon's Unix socket (wireless EA relay) and on the cable (a fake libiap2client), and its
web dashboard on the TCP port needs the pairing key.

    python3 -I test_vdata_transports.py [CC]

Builds the server and the fake library into a temporary directory; nothing is installed.
"""
import hashlib
import hmac
import json
import os
import socket
import struct
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
CC = sys.argv[1] if len(sys.argv) > 1 else "cc"


def build(tmp):
    flags = ["-std=gnu99", "-O1", "-Wall", "-Wextra", "-Werror"]
    src = [os.path.join(HERE, n) for n in ("pcm4_vdata_main.c", "pcm4_vdata.c", "pcm4_vdata_http.c")]
    subprocess.run([CC, *flags, *src, "-ldl", "-o", os.path.join(tmp, "pcm4-vdata")], check=True)
    subprocess.run([CC, *flags, "-shared", "-fPIC", os.path.join(HERE, "test_fake_iap2client.c"),
                    "-o", os.path.join(tmp, "libiap2client.so.1")], check=True)


def snap(path, seq, speed):
    vals = [0.0] * 51
    vals[0] = speed
    vals[37] = -3.0
    hdr = b"PVD2" + bytes([1, 51]) + b"\0\0" + struct.pack("<IIQ", seq, 5000, 1 | 1 << 37)
    with open(path + ".new", "wb") as f:
        f.write(hdr + struct.pack("<51f", *vals))
    os.replace(path + ".new", path)


def frame(t, p=b""):
    return b"PV\x01" + bytes([t]) + struct.pack("<H", len(p)) + p


def rd(s):
    h = b""
    while len(h) < 6:
        chunk = s.recv(6 - len(h))
        assert chunk, "closed"
        h += chunk
    n = struct.unpack("<H", h[4:6])[0]
    p = b""
    while len(p) < n:
        p += s.recv(n - len(p))
    return h[3], p


def hello(s):
    an = os.urandom(16)
    s.sendall(frame(0x01, b"\x01" + an))
    t, ack = rd(s)
    assert t == 0x02, t
    return an, ack


def data_flow(s, label, snap_path, seq):
    s.sendall(frame(0x10))
    t, p = rd(s)
    assert t == 0x11 and struct.unpack("<H", p[:2])[0] == 51, label
    s.sendall(frame(0x20, struct.pack("<HB", 0, 10) + struct.pack("<HB", 37, 0)))
    t, p = rd(s)
    assert t == 0x21, (label, t)
    snap(snap_path, seq, 77.5)
    deadline = time.time() + 3
    while time.time() < deadline:
        t, p = rd(s)
        if t == 0x21 and struct.pack("<f", 77.5) in p:
            return
    raise AssertionError(f"{label}: updated speed never arrived")


def pair(s, label):
    an, ack = hello(s)
    s.sendall(frame(0x05))
    t, p = rd(s)
    assert t == 0x06, (label, "pairing refused", t, p)
    key = p[:32]
    assert hashlib.sha256(key).digest()[:8] == p[32:40]
    return key, ack


def auth(s, key, label):
    an, ack = hello(s)
    assert ack[-1] & 0x02, label
    mac = hmac.new(key, b"PVD1" + an + ack[1:17], hashlib.sha256).digest()
    s.sendall(frame(0x03, mac))
    t, p = rd(s)
    assert t == 0x04 and p[0] == 0, (label, t, p)
    return ack


def http(port, path):
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{port}{path}", timeout=3) as r:
            return r.status, r.read(), r.headers
    except urllib.error.HTTPError as e:
        return e.code, e.read(), e.headers


def main():
    with tempfile.TemporaryDirectory(prefix="pcm4-vdata-") as tmp:
        build(tmp)
        state = os.path.join(tmp, "state")
        os.mkdir(state)
        snap_path = os.path.join(tmp, "vdata.bin")
        snap(snap_path, 1, 42.0)
        unix_path = os.path.join(tmp, "ea.sock")
        cable_path = os.path.join(tmp, "cable.sock")
        ipod = os.path.join(tmp, "ipod0")
        open(ipod, "w").close()
        cable = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        cable.bind(cable_path)
        cable.listen(1)
        with socket.socket() as probe:
            probe.bind(("127.0.0.1", 0))
            port = probe.getsockname()[1]
        env = dict(os.environ, LD_LIBRARY_PATH=tmp, FAKE_IAP2_SOCK=cable_path)
        log = os.path.join(tmp, "vdata.log")
        server = subprocess.Popen([os.path.join(tmp, "pcm4-vdata"), "--file", snap_path, "--state", state,
                                   "--bind", "127.0.0.1", "--port", str(port), "--unix", unix_path,
                                   "--eap", "local.pcm4.vdata", "--eap-dev", ipod, "--log", log], env=env)
        try:
            for _ in range(50):
                if os.path.exists(unix_path):
                    break
                time.sleep(0.05)
            results = []

            # 1. TCP: first pairing is open on Wi-Fi.
            tcp = socket.create_connection(("127.0.0.1", port))
            key, ack = pair(tcp, "tcp")
            assert ack[-1] & 0x01 and not ack[-1] & 0x04
            data_flow(tcp, "tcp", snap_path, 2)
            tcp.close()
            results.append("tcp pair+data")
            # Wi-Fi pairing is closed now; HMAC auth works.
            tcp = socket.create_connection(("127.0.0.1", port))
            an, ack = hello(tcp)
            assert not ack[-1] & 0x01
            tcp.sendall(frame(0x05))
            t, p = rd(tcp)
            assert t == 0x7F and p[0] == 3
            tcp.close()
            tcp = socket.create_connection(("127.0.0.1", port))
            auth(tcp, key, "tcp")
            data_flow(tcp, "tcp-auth", snap_path, 3)
            tcp.close()
            results.append("tcp pairing closed + auth+data")

            # 2. Unix socket (the daemon's wireless EA relay): Wi-Fi pairing rules.
            ea = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            ea.connect(unix_path)
            an, ack = hello(ea)
            assert not ack[-1] & 0x05, "wifi-ea: no pairing after the first, not wired"
            ea.sendall(frame(0x05))
            t, p = rd(ea)
            assert t == 0x7F and p[0] == 3
            ea.close()
            ea = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            ea.connect(unix_path)
            auth(ea, key, "wifi-ea")
            data_flow(ea, "wifi-ea", snap_path, 4)
            # wrong key: refused, the session survives two failures
            ea2 = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            ea2.connect(unix_path)
            an, ack = hello(ea2)
            ea2.sendall(frame(0x03, b"\0" * 32))
            t, p = rd(ea2)
            assert t == 0x04 and p[0] == 1
            ea2.close()
            ea.close()
            results.append("unix pairing closed + auth+data + bad mac")

            # 3. Cable (fake libiap2client): pairing is always open on the cable.
            cable.settimeout(5)
            conn, _ = cable.accept()
            ckey, ack = pair(conn, "cable")
            assert ack[-1] & 0x04 and ack[-1] & 0x01 and ckey == key
            data_flow(conn, "cable", snap_path, 5)
            conn.close()
            results.append("cable pair+data")

            # 4. Web dashboard.
            code, body, headers = http(port, "/")
            assert code == 200 and b"PCM4 vehicle data" in body and "text/html" in headers["Content-Type"]
            assert "connect-src 'self'" in headers["Content-Security-Policy"]
            for path in ("/api/data", "/api/catalog", "/api/data?t=" + "00" * 16):
                assert http(port, path)[0] == 401, path
            assert http(port, "/nothing")[0] == 404
            hello_js = json.loads(http(port, "/api/hello")[1])
            assert not hello_js["pairing_open"] and hello_js["key_id"] == hashlib.sha256(key).hexdigest()[:16]
            assert http(port, "/api/pair?c=" + hello_js["nonce"])[0] == 403
            assert http(port, "/api/pair?c=" + "11" * 16)[0] == 400
            an = os.urandom(16)
            bad = http(port, f"/api/auth?c={hello_js['nonce']}&a={an.hex()}&m={'00' * 32}")
            assert bad[0] == 401
            # the nonce was used once
            mac = hmac.new(key, b"PVD1" + an + bytes.fromhex(hello_js["nonce"]), hashlib.sha256).hexdigest()
            assert http(port, f"/api/auth?c={hello_js['nonce']}&a={an.hex()}&m={mac}")[0] == 400
            h2 = json.loads(http(port, "/api/hello")[1])
            mac = hmac.new(key, b"PVD1" + an + bytes.fromhex(h2["nonce"]), hashlib.sha256).hexdigest()
            code, body, _ = http(port, f"/api/auth?c={h2['nonce']}&a={an.hex()}&m={mac}")
            assert code == 200, code
            token = json.loads(body)["token"]
            cat = json.loads(http(port, "/api/catalog?t=" + token)[1])
            assert len(cat["signals"]) == 51 and cat["signals"][0]["path"] == "Vehicle.Speed"
            snap(snap_path, 6, 88.25)
            time.sleep(0.2)
            d = json.loads(http(port, "/api/data?t=" + token)[1])
            assert not d["stale"] and [0, 88.25] in d["v"] and [37, -3] in d["v"], d
            # pairing window opens web pairing too
            open(os.path.join(state, "vdata-pair.open"), "w").close()
            h3 = json.loads(http(port, "/api/hello")[1])
            assert h3["pairing_open"]
            code, body, _ = http(port, "/api/pair?c=" + h3["nonce"])
            assert code == 200 and bytes.fromhex(json.loads(body)["key"]) == key
            assert not os.path.exists(os.path.join(state, "vdata-pair.open"))
            # five failures lock authentication
            for _ in range(5):
                h = json.loads(http(port, "/api/hello")[1])
                http(port, f"/api/auth?c={h['nonce']}&a={an.hex()}&m={'00' * 32}")
            h = json.loads(http(port, "/api/hello")[1])
            mac = hmac.new(key, b"PVD1" + an + bytes.fromhex(h["nonce"]), hashlib.sha256).hexdigest()
            assert http(port, f"/api/auth?c={h['nonce']}&a={an.hex()}&m={mac}")[0] == 429
            # PVD still works on the same port after web traffic
            tcp = socket.create_connection(("127.0.0.1", port))
            auth(tcp, key, "tcp-after-web")
            tcp.close()
            results.append("web page + token-only API + pairing window + lockout")

            logtext = open(log).read()
            assert key.hex() not in logtext and token not in logtext
            assert "wifi-ea: session authenticated" in logtext and "cable: paired over the cable" in logtext
            results.append("log has no key/token")
        except BaseException:
            if os.path.exists(log):
                sys.stderr.write("--- vdata.log tail ---\n" + open(log).read()[-1500:])
            raise
        finally:
            server.terminate()
            server.wait(5)
        assert not os.path.exists(unix_path)
        print("vdata transports PASS: " + "; ".join(results))


if __name__ == "__main__":
    main()
