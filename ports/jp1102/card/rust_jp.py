"""Build the JP daemon sources for armle-v7 using local Rust and the QNX std port."""

import hashlib
import os
import shlex
import shutil
import subprocess as sp
import sys
import tarfile
from pathlib import Path

from cross import CC, LD, A, P, Q, T, Y, Z

RT = P / ".tools/rust082"
WR = P / "private/rust"
DA = WR / "daemon"
R = P / ".tools/rgi"
home = RT / "cargo"


def command(*args):
    sp.run(args, cwd=DA, check=True)


def wrapper(name, args):
    f = WR / name
    f.write_text("#!/bin/sh\nexec " + shlex.join(list(map(str, args))) + ' "$@"\n')
    f.chmod(0o755)
    return str(f)


def setup():
    os.environ.update(CARGO_HOME=str(home), PATH=str(RT / "tool/bin") + ":" + os.getenv("PATH", ""))
    if DA.exists():
        raise ValueError("Use a fresh lab to rebuild the daemon")
    DA.mkdir(parents=True)
    if "87e5904f5" not in sp.check_output(["rustc", "-V"], text=True):
        raise ValueError("compiler mismatch")
    if (
        sp.check_output(["git", "-C", R, "rev-parse", "HEAD"], text=True).strip()
        != "a76f46935a3047b9b3c1928cd58731a80218fbf7"
    ):
        raise ValueError("source")
    with sp.Popen(["git", "-C", R, "archive", "HEAD", "wireless/daemon"], stdout=sp.PIPE) as p:
        with tarfile.open(fileobj=p.stdout, mode="r|") as archive:
            for member in archive:
                if not member.isfile():
                    continue
                member.name = str(Path(member.name).relative_to("wireless/daemon"))
                archive.extract(member, DA, filter="data")
    if p.returncode:
        raise ValueError("RGI archive failed")
    shutil.copytree(A / "gpl-source/daemon", DA, dirs_exist_ok=True)
    # RGI declares the same C function twice. Match wifi_ie.rs and the
    # char *const argv[] parameter of qnx_process.c in both declarations.
    diag = DA / "src/net_diag.rs"
    text = diag.read_text()
    for old, new in [
        ("argv: *const *const std::ffi::c_char,", "argv: *const *mut std::ffi::c_char,"),
        ("                ptrs.as_ptr(),", "                ptrs.as_ptr().cast(),"),
    ]:
        if text.count(old) != 1:
            raise ValueError("unexpected net_diag capture interface")
        text = text.replace(old, new)
    diag.write_text(text)


def link(args):
    flags = []
    for f in args:
        if f.startswith("-Wl,"):
            flags.extend(x for x in f[4:].split(",") if x not in ["-pie", "--eh-frame-hdr"])
        elif f in (
            "-lgcc_s",
            "-lgcc",
            "-nodefaultlibs",
            "-nostdlib",
            "-marm",
            "-pie",
            "-no-pie",
            "-static-libgcc",
        ) or f.startswith(("-march=", "-fuse-ld=")):
            continue
        else:
            flags.append(f)
    syslib = Y / "lib"
    libraries = ["-lc", "-lsocket", "-lm", "-l:libc.a", T / "libbuiltins.a"]
    libraries.insert(0, T / "unwind_shim.o")
    cmd = [
        *LD,
        "--image-base=0x100000",
        "--dynamic-linker",
        "/usr/lib/ldqnx.so.2",
        syslib / "crt1.o",
        syslib / "crti.o",
        syslib / "crtbegin.o",
        *flags,
        *libraries,
        syslib / "crtend.o",
        syslib / "crtn.o",
    ]
    (WR / "link.log").write_text(shlex.join(list(map(str, cmd))))
    sp.run(cmd, check=True)


def main():
    setup()
    ack = DA / "vendor/iap2-link/src/lib.rs"
    if "late_piggyback_after_burst_does_not_block_zero_ack_tunnel" not in ack.read_text():
        raise ValueError("Apply #41 before building the JP daemon")
    if not (DA / "src/jp_devices.rs").is_file():
        raise ValueError("Apply #42 before building the JP daemon")
    command(*CC, "-O2", "-c", Q / "rust/shim/unwind_shim.c", "-o", T / "unwind_shim.o")
    os.environ.update(
        PCM4_JP_DEVICES="1",
        CC=wrapper("cc", CC + ["-O2"]),
        AR=wrapper("ar", [Z, "ar"]),
        RUSTFLAGS="-C linker="
        + wrapper("link", [sys.executable, "-B", __file__, "link"])
        + " --remap-path-prefix="
        + str(P)
        + "=/build --remap-path-prefix="
        + str(RT.resolve())
        + "=/toolchain",
    )
    target = Q / "rust/armv7-unknown-nto-qnx650.json"
    command(
        "cargo",
        "build",
        "--offline",
        "--locked",
        "--release",
        "-Zbuild-std=std,panic_abort",
        "-Zbuild-std-features=",
        "-Zjson-target-spec",
        "--target",
        target,
        "--bin",
        "wireless-daemon",
        "--features",
        "local-only-without-uplink",
    )
    shutil.copy2(DA / "target" / target.stem / "release/wireless-daemon", T / "wireless-daemon")
    print(hashlib.sha256((T / "wireless-daemon").read_bytes()).hexdigest())


if __name__ == "__main__":
    if sys.argv[1:2] == ["link"]:
        link(sys.argv[2:])
    else:
        main()
