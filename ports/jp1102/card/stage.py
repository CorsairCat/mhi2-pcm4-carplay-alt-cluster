"""Stage the exact Japanese overlay in memory. Never modify a donor file."""

import hashlib
import json
import os
import re
import runpy
import struct
import subprocess
import sys
import tempfile
import zipfile
from pathlib import Path

from cross import A, D, P, S, T, Z

sys.path.insert(0, str(S.parent))
if not (S.parent / "build_hmi.py").is_file():
    raise SystemExit("This opt-in builder requires the updated #42 and #43 on a base containing #41.")
from build_hmi import JXE, check_inputs  # noqa: E402
from test_native import bt, require, si  # noqa: E402

F = Path(os.environ["JP1102_APP"]).resolve()
R = P / ".tools/rgi"
PROF = "pcm4-select/profiles/"
B = PROF + "mu1394/"
E = B + "files/"
W = "pcm4-wireless/"
K = "pcm4ac-kit/"
V = K + "wired/"
FULL = V + "full/"
JP = PROF + "jp1102/"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def digest(f):
    return sha(f.read_bytes())


def one(src, a, b):
    require(src.count(a) == 1, "Template differs: " + str(a[:65]))
    return src.replace(a, b)


def segments(data):
    require(data[:6] == b"\x7fELF\x01\x01", "expected little endian ELF32")
    (start,) = struct.unpack_from("<I", data, 28)
    stride, count = struct.unpack_from("<HH", data, 42)
    segments = []
    for i in range(count):
        typ, off, virt, phys, size, mem, flags, align = struct.unpack_from(
            "<8I", data, start + i * stride
        )
        if typ == 1:
            require(off + size <= len(data), "short segment")
            segments.append((virt, flags, mem, align, data[off : off + size]))
    require(len(segments) >= 2, "missing PT_LOAD")
    return segments


def btprofile(root):
    require(
        subprocess.check_output(["git", "-C", R, "rev-parse", "HEAD"], text=True).strip()
        == "a76f46935a3047b9b3c1928cd58731a80218fbf7",
        "RGI version",
    )
    for name in ["build_universal_blob.py", "eir.c", "phone_sdp.h", "graft.c"]:
        path = "wireless/graft/" + name
        data = subprocess.check_output(["git", "-C", R, "show", "HEAD:" + path])
        if name == "graft.c":
            data = (A / "gpl-source/hook/wireless/graft/graft.c").read_bytes()
            # The QNX 6.5 endpoint may disappear when USB takes ownership.
            header = (P / ".tools/qnx65/sdp/target/qnx6/usr/include/sys/socket.h").read_bytes()
            require(b"MSG_NOSIGNAL\t0x0800" in header, "QNX send flags")
            data = one(
                data,
                b"SEND(fd, data, count, 0x80); /* MSG_DONTWAIT */",
                b"SEND(fd, data, count, 0x0880); /* MSG_DONTWAIT | MSG_NOSIGNAL */",
            )
        if name.endswith(".py"):
            data = one(data, b"'-marm',", b"'-marm', '-mno-unaligned-access', '-mfpu=vfpv3-d16',")
            data = one(
                data,
                b"run('ld.lld', '-flavor', 'gnu',",
                b"run(" + repr(str(Z)).encode() + b", 'ld.lld',",
            )
        (root / name).write_bytes(data)
    subprocess.run(
        [sys.executable, "-B", root / "build_universal_blob.py"],
        cwd=root,
        stdout=subprocess.DEVNULL,
        check=True,
    )
    blob = root / "out"
    require(
        digest(D / "btstack") == "f4d66d644deda42f37b12b1b259279f864744d9b7d3fbcb564115d44011f2e2b",
        "JP BT input",
    )
    target = root / "btstack"
    rc, result = bt.apply_graft(str(blob), str(D / "btstack"), str(target))
    require(rc == 0 and result["status"] == "patched", "BT profile failed")
    data = target.read_bytes()
    require(bt.has_current_graft(data), "BT postcondition")
    require(len(segments(data)) == len(segments((D / "btstack").read_bytes())) + 2, "BT segment count")
    return data


def core(release, work):
    require(digest(D / "lsd.jxe") == JXE, "JXE")
    require((D / "result.txt").read_text().strip() == "COMPLETE", "collector")
    require(
        (F / "eso/telephone/start-ap.sh").read_bytes() == release[W + "pcm4ac-start-ap.stock"],
        "JP hotspot startup",
    )
    require(
        digest(D / "uaputl") == "e0bf19668b3a300d2591462c94415fce9f7b82684d5fc8509d1ae4e380634d0e",
        "uaputl",
    )
    units = {"btstack": btprofile(work)}
    jp = (D / "dio_manager").read_bytes()
    require(
        sha(jp) == "0ac586d6cd1c76d70d17b512feb8c40b1fad2d75f535a3c4f0707ed0688b18a2", "DIO identity"
    )
    require(digest(D / "smartphone_integrator") == si.PCM4_JP_POG24_MU1102_SI_SHA256, "SI input")
    target = work / "smartphone_integrator"
    rc, result = si.apply_si_stage2(str(D / "smartphone_integrator"), str(target))
    require(rc == 0 and result["hooks"] == 6, "SI layout")
    units[target.name] = target.read_bytes()
    require(
        segments(units[target.name]) == segments(release[E + W + "wireless/" + target.name]),
        "SI executable segments",
    )
    return units


WIDE = "eso/hmi/lsd/jars/g24cp.jar"
REC = W + "restore-kit/"


def sums(files, names, base=""):
    return "".join(sha(files[base + n]) + "  " + n + "\n" for n in sorted(names)).encode()


def refresh(files, name, base):
    names = [line.split()[1] for line in files[name].decode().splitlines()]
    files[name] = sums(files, names, base)


def replace_stock(src, orig):
    for field in orig:
        src = src.replace(orig[field].encode(), digest(D / field).encode())
    return src


def startup_order():
    # Reuse the upstream mover. Both checks bind the generated order to this JXE.
    with zipfile.ZipFile(D / "lsd.jxe") as z:
        stock = z.read("resources/hmi_startup.json")
    require(sha(stock) == "20d4192440d801a027a197a5261d19d5036838fa135d4c0f1835c252bdd3e5e9",
            "JP startup resource")
    moved = runpy.run_path(str(A / "wireless-us/startup_order.py"))["move"](stock)
    require(sha(moved) == "98716188caf161970a2ae1b23e757423a689ff67552499319ffbff9bf391ca79",
            "JP startup order")
    return moved


def jp_lsd(r):
    stock = (D / "lsd.sh").read_bytes()
    old = r[FULL + "lsd.sh"]
    boot = old[old.index(b"# PCM4 projection:") : old.index(b"# Java home:")]
    nav = (
        old[
            old.index(b"# PCM4 (0.7.18)") : old.index(
                b'VMOPTIONS="$VMOPTIONS -DWAIT_FOR_MAP_AVAILABLE=$PCM4_NAV_WAIT"'
            )
        ]
        + b'VMOPTIONS="$VMOPTIONS -DWAIT_FOR_MAP_AVAILABLE=$PCM4_NAV_WAIT"'
    )
    order = one((S / "startup.sh.in").read_bytes().rstrip(), b"@SHA@", sha(startup_order()).encode())
    order = one(order, b"@SIZE@", str((D / "lsd.jxe").stat().st_size).encode())
    stock = one(stock, b'VMOPTIONS="$VMOPTIONS -Dipl.config.dir.hmi_startup=$BASE_DIR/lsd"', order)
    stock = one(stock, b"# Java home:", boot + b"# Java home:")
    stock = one(stock, b'VMOPTIONS="$VMOPTIONS -DWAIT_FOR_MAP_AVAILABLE=20000"', nav)
    return stock + b"\n" + old[old.index(b"# PCM4 (v0.6.7)") :]


def merge_pf(r, files):
    for name in ["pf.conf", "pf.ppp0.conf", "pf.mlan0.conf", "pf.ecm0.conf"]:
        base = W + "saved-pf/"
        src = base + "stock/" + name
        dst = base + "modified/" + name
        jp = (D / name).read_bytes()
        anchor = (
            b'anchor "PCM4WirelessCarPlay" in on uap0 inet from (uap0:network) to any\n'
            b'load anchor "PCM4WirelessCarPlay" from "/etc/pcm4-carplay-pf.conf"\n'
        )
        require(
            one(r[E + dst], anchor, b"") == r[E + src] and b"PCM4WirelessCarPlay" not in jp,
            "PF reference",
        )
        fence = b"block in quick on $wlan_if from any to ($wlan_if)\n"
        require(re.search(rb'(?m)^wlan_if\s*=\s*"uap0"\s*$', jp), "JP hotspot binding")
        files[src] = jp
        files[dst] = one(jp, fence, anchor + fence)
        require(files[dst].replace(anchor, b"") == jp, "PF reversal")


def verify_arm():
    from arm_gate import check_link, check_runtime

    check_runtime(T / "libbuiltins.a")
    facts = {}
    for name in ["pcm4-projection-runtime", "libpcm4-carplay.so", "wireless-daemon"]:
        cmd = [
            sys.executable,
            "-B",
            A / "tools/check_qnx_target.py",
            T / name,
            "--libc",
            D / "libc.so.3",
            "--dependency",
            D / "libsocket.so.3",
        ]
        if name.endswith(".so"):
            cmd.append("--shared")
        report = json.loads(subprocess.check_output(cmd))
        require(report["static_gate_passes"], name)
        report["arm_runtime_symbols"] = check_link((T / name).read_bytes(), name)
        facts[name] = report
    (T / "validation.json").write_text(json.dumps(facts, indent=2) + "\n")


def wired(r, f):
    rows = [line.split("|") for line in r[E + FULL + "manifest"].decode().splitlines()]
    orig = {name: stock for name, _, _, _, stock in rows if stock != "NEW"}
    require(set(orig) == {"lsd.sh", "dio_manager"}, "wired stock list")
    f[FULL + "dio_manager"] = (D / "dio_manager").read_bytes()
    f[FULL + "install.sh"] = one(
        f[FULL + "install.sh"],
        b'        directory=$(dirname "$prefix$target");mkdir -p "$directory"',
        b"""        if [ "$source" = dio_manager ] && [ "$expected" = "$original" ]; then
            "$verify" "$prefix$target" "$original" || fail 'OEM DIO changed during installation'
            continue
        fi
        directory=$(dirname "$prefix$target");mkdir -p "$directory"\n""".rstrip(),
    )
    f[FULL + "lsd.sh"] = jp_lsd(r)
    f[FULL + "pcm4-cluster-addon.jar"] = (P / "private/hmi-lab.jar").read_bytes()
    for name in ["pcm4-projection-runtime", "libpcm4-carplay.so"]:
        f[FULL + name] = (T / name).read_bytes()
    f[W + "libpcm4-carplay.so"] = f[FULL + "libpcm4-carplay.so"]
    f[V + "safe-area/custom.conf"] = b"PCM4SAFE1\n15 15 1170 570\nEND1\n"
    # Keep the release verifier for the card, boot watcher and recovery kit.
    require(
        f[FULL + "pcm4-verify"] == f[K + "integration/pcm4-verify"]
        and sha(f[FULL + "pcm4-verify"])
        == "1c1ee7eedc0e846f0e84fecdb13996a0116d04eb2df14385366f78f1bd0f707a"
        and sha(f[W + "pcm4-verify"])
        == "33b70ae13f076e9b3b389cdb531b4d5dda5404263564adb7a87e15bc4e77aafc",
        "upstream verifier mismatch",
    )
    for n in [V + "complete.sh", K + "integration/install.sh", FULL + "install.sh"]:
        f[n] = replace_stock(f[n], orig)
    # Explicit initial map for new settings. Do not overwrite a saved preference.
    f[V + "complete.sh"] = one(
        f[V + "complete.sh"],
        b'echo wired > "$app/complete-install"',
        b'''if [ ! -f "$app/cluster-view" ]; then echo map-only > "$app/cluster-view"; fi
echo wired > "$app/complete-install"''',
    )
    allow = {}
    for row in rows:
        name, path, perm, old, stock = row
        row[3] = sha(f[FULL + name])
        allow[path] = [row[3]]
        if stock != "NEW":
            row[4] = digest(D / name)
            if row[4] != row[3]:
                allow[path].append(row[4])
    f[FULL + "manifest"] = "".join("|".join(row) + "\n" for row in rows).encode()
    f[V + "known-variants.manifest"] = "".join(
        k + "|" + s + "\n" for k, variants in sorted(allow.items()) for s in variants
    ).encode()
    refresh(f, FULL + "SHA256SUMS", FULL)
    return allow


def identity(r, f, allow):
    text = ["# JP POG24 P1102 HW055 only. All listed identities are required unless marked opt."]

    def row(kind, path, *hashes):
        require(all(re.fullmatch("[0-9a-f]{64}", h) for h in hashes), path)
        text.append(" ".join([kind, path, ",".join(sorted(set(hashes)))]))

    for line in r[B + "identity.manifest"].decode().splitlines():
        if not line or line.startswith("#"):
            continue
        kind, path, values = line.split()
        base = Path(path).name
        if path in allow:
            row(kind, path, *allow[path])
        elif base == "pcm4-supervisor":
            continue
        elif base in ["btstack", "smartphone_integrator"]:
            accepted = [digest(D / base)]
            if kind == "need":
                accepted.append(sha(f[W + "dispatch/" + base]))
            row(kind, path, *accepted)
        elif base.startswith("pf.") and base.endswith("conf"):
            row(
                kind,
                path,
                *[sha(f[W + "saved-pf/" + prefix + "/" + base]) for prefix in ("stock", "modified")],
            )
        else:
            require((D / base).is_file(), path)
            if base not in ("libutil.so", "lsd.jxe"):
                require(digest(D / base) in values, "shared JP dependency " + base)
            row(kind, path, digest(D / base))
    row("need", "/mnt/app/" + WIDE, digest(D / "tree/mnt/app" / WIDE))
    row("iap2", "/mnt/system/etc/mm/iap2.cfg", digest(D / "iap2.cfg"))
    row(
        "need", "/mnt/app/armle/sbin/uaputl", digest(D / "uaputl"), sha(f[W + "uaputl/e0bf1966/uaputl"])
    )
    row("opt", "/mnt/app/root/pcm4-wireless/wired/uaputl", digest(D / "uaputl"))
    row(
        "need",
        "/mnt/app/eso/telephone/start-ap.sh",
        digest(F / "eso/telephone/start-ap.sh"),
        sha(f[W + "pcm4ac-start-ap.sh"]),
    )
    return ("\n".join(text) + "\n").encode()


def runtime(files, work):
    # Only apply reviewed text hunks to the pinned release. Derive the boot
    # check from the actual local build, never from another person's card.
    patch = one(
        (S / "runtime.patch").read_bytes().replace(b"\n\n", b"\n \n"),
        b"@JP_LIB_SHA256@",
        sha(files[W + "libpcm4-carplay.so"]).encode(),
    )
    scripts = [
        "boot", "carplay-child", "pcm4ac-iap2-align", "runtime", "manage", "carplay",
        "pcm4ac-start-ap", "pcm4ac-wifi-ap", "pcm4ac-firewall", "saved-readback",
    ]
    (work / W).mkdir()
    for script in scripts:
        path = W + script + ".sh"
        (work / path).write_bytes(files[path])
    subprocess.run(["git", "apply", "--whitespace=error", "-"], input=patch, cwd=work, check=True)
    runtime_path = work / W / "runtime.sh"
    runtime_path.write_bytes(one(runtime_path.read_bytes(), b"@JP_SUPERVISOR@",
                                 (S / "supervisor.sh.in").read_bytes().rstrip()))
    for script in scripts:
        path = W + script + ".sh"
        subprocess.run(["sh", "-n", work / path], check=True)
        files[path] = (work / path).read_bytes()


def stage(r):
    verify_arm()
    check_inputs()
    # Pin additional software components. All PF and configuration content
    # is supplied locally. The selector will also check the target's copies.
    for name, expected in {
        "lsd.sh": "7ad5a6a08589591c48ca0d492e1793977eb2256ec32474b08306b4f9882fc091",
        "libutil.so": "be8ec0f8de202a547411b00d2c0b0761ed8a8446df2e450fd819a5edcf8f79f6",
        "tree/mnt/app/" + WIDE: "0d0a233828db0612b3431b8eb970bce5840943138b6f66bd7816c0a50bfca15c",
    }.items():
        require(digest(D / name) == expected, "unexpected JP software input " + name)
    f = {k: v for k, v in r.items() if k.startswith((W, K))}
    f.update({k[len(E) :]: v for k, v in r.items() if k.startswith(E)})
    allow = wired(r, f)
    with tempfile.TemporaryDirectory(dir=P / "private") as tmp:
        units = core(r, Path(tmp))
        runtime(f, Path(tmp))
    daemon = (T / "wireless-daemon").read_bytes()
    require(
        all(x in daemon for x in [b"jp-request", b"jp-state", b"jp-priority", b"jp191-hold"]), "JP devices missing"
    )
    f[W + "wireless-daemon"] = daemon
    f[W + "startup/hmi_startup.json"] = startup_order()
    f[W + "payload.sha256"] += b"0  factory.sha256\n0  startup/hmi_startup.json\n"
    f[W + "region.conf"] = (
        r[E + W + "region.conf"]
        .replace(b"region=mu1394", b"region=jp1102")
        .replace(b"label=EU", b"label=JP")
        .replace(b"MHI2_ER_POG11_K5126_1", b"MHI2_JP_POG24_P1102")
        .replace(b"MU1394", b"MU1102")
    )
    f[W + "region.conf"] = one(f[W + "region.conf"], b"iap2_align=on", b"iap2_align=off")
    f[W + "pcm4ac-build"] = b"PCM4 CarPlay v0.8.4-rc2 JP experimental local build\n"
    for n in ("btstack", "smartphone_integrator"):
        f[W + "wireless/" + n] = units[n]
    f[W + "wireless/dio_manager"] = (D / "dio_manager").read_bytes()
    f[W + "factory.sha256"] = "".join(
        digest(D / Path(path).name) + "  " + path + "\n"
        for path in [
            "eso/bin/apps/btstack",
            "eso/bin/apps/smartphone_integrator",
            "eso/lib/libairplay.so",
            "eso/bin/apps/dio_manager",
        ]
    ).encode()
    merge_pf(r, f)
    f[W + "identity.manifest"] = identity(r, f, allow)
    refresh(f, W + "saved-pf.sha256", W)
    for n in ["saved-pf.sha256", "factory.sha256", "carplay.sh", "manage.sh"]:
        f[REC + n] = f[W + n]
    for p in list(f):
        if p.startswith(REC + K):
            rel = p[len(REC) :]
            if rel in f:
                f[p] = f[rel]
    refresh(f, W + "payload.sha256", W)
    require(len(f[W + "identity.manifest"].splitlines()) == 30, "JP profile size")
    return f
