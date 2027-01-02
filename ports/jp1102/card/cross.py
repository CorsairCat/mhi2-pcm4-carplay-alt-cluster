"""Apple Silicon host -> armle-v7 QNX 6.5, project-local Clang/LLD toolchain."""

import hashlib
import os
import subprocess as sp
from pathlib import Path

S = Path(__file__).resolve().parent
A = S.parents[2]
P = Path(os.environ["JP1102_LAB"]).resolve()
if P == A or A in P.parents:
    raise ValueError("Use a private JP1102_LAB outside this repository")
Q = P / ".tools/qnx65"
X = Q / "sdp/target/qnx6"
Y = X / "armle-v7"
Z = P / ".tools/llvm/ziglang/zig"
T = P / "private/arm"
N = A / "native"
D = Path(os.environ["JP1102_EXPORT"]).resolve()
CC = [
    "clang",
    "-target",
    "armv7-none-eabi",
    "-march=armv7-a",
    "-marm",
    "-mfloat-abi=softfp",
    "-mfpu=vfpv3-d16",
    "-mlittle-endian",
    "-fno-short-enums",
    "-fno-common",
    "-fno-addrsig",
    "-std=gnu99",
    "-D__QNX__",
    "-D__QNXNTO__",
    "-D__ARM__",
    "-D__unix__",
    "-D__unix",
    "-D_QNX_SOURCE",
    "-D__LITTLEENDIAN__",
    "-nostdinc",
    "-isystem",
    X / "usr/include",
    "-isystem",
    sp.check_output(["clang", "-print-resource-dir"], text=True).strip() + "/include",
    "-Wno-unknown-attributes",
    "-Wno-ignored-attributes",
    "-Werror=implicit-function-declaration",
    "-ffunction-sections",
    "-fdata-sections",
]
LD = [
    Z,
    "ld.lld",
    "-m",
    "armelf",
    "--hash-style=sysv",
    "-z",
    "max-page-size=4096",
    "-z",
    "common-page-size=4096",
    "-z",
    "defs",
    "--gc-sections",
    "--no-rosegment",
    "--exclude-libs=libbuiltins.a",
    "--build-id=sha1",
    "-L",
    Y / "lib",
    "-L",
    Y / "usr/lib",
]


def run(*args):
    r = sp.run(args, cwd=T)
    if r.returncode:
        raise SystemExit("Failed: " + " ".join(map(str, args[:4])))


def build(name, files, flags=(), libs=(), opt="-O1", shared=False):
    obj = T / (name + ".objects")
    obj.mkdir(exist_ok=True, parents=True)
    objs = []
    for src in files:
        out = obj / (src.stem + ".o")
        extra = (
            ["-O2", "-mno-unaligned-access", "-fno-vectorize", "-fno-slp-vectorize"]
            if name == "libpcm4-carplay.so" and src.name in ("pcm4_identity.c", "alt111_video.c")
            else [opt]
        )
        # JP ARM signal 10: clang coalesced the unaligned AVCC length
        # bytes to LDRH even at -O0. Keep byte accesses in the full receiver.
        if (
            name in ("libpcm4-carplay.so", "pcm4-projection-runtime")
            and "-mno-unaligned-access" not in extra
        ):
            extra += ["-mno-unaligned-access", "-fno-vectorize", "-fno-slp-vectorize"]
        run(*CC, *extra, *(["-fPIC"] if shared else []), *flags, "-c", src, "-o", out)
        objs.append(out)
    lib = Y / "lib"
    mode = (
        ["-shared", "-soname", name]
        if shared
        else ["--image-base=0x100000", "--dynamic-linker", "/usr/lib/ldqnx.so.2", lib / "crt1.o"]
    )
    run(
        *LD,
        *mode,
        lib / "crti.o",
        lib / "crtbegin.o",
        *objs,
        *libs,
        "-lc",
        "-l:libc.a",
        T / "libbuiltins.a",
        lib / "crtend.o",
        lib / "crtn.o",
        "-o",
        T / name,
    )
    from arm_gate import check_link

    check_link((T / name).read_bytes(), name)
    print(
        name, (T / name).stat().st_size, hashlib.sha256((T / name).read_bytes()).hexdigest(), flush=True
    )


def build_all():
    if (
        sp.check_output(["git", "-C", Q, "rev-parse", "HEAD"], text=True).strip()
        != "baa45224f18ae6b13c2e9c77c6663bb8181eb6a1"
    ):
        raise SystemExit("QNX tree mismatch")
    T.mkdir(parents=True, exist_ok=True)
    run(
        Z,
        "build-lib",
        S / "arm_runtime.zig",
        "-target",
        "arm-freestanding-eabi",
        "-mcpu=cortex_a9",
        "-O",
        "ReleaseSmall",
        "-fPIC",
        "-ffunction-sections",
        "-fcompiler-rt",
        "-femit-bin=" + str(T / "libbuiltins.a"),
        "--global-cache-dir",
        P / "private/zig-cache",
        "--cache-dir",
        P / "private/zig-cache-local",
    )
    from arm_gate import check_runtime

    check_runtime(T / "libbuiltins.a")
    flags = ["-I", N, "-include", N / "profiles/jp1102.h"]

    def native(s):
        return [N / (f + ".c") for f in s.split()]

    build(
        "pcm4-projection-runtime",
        native(
            "pcm4_mu1476_display pcm4_nv_binding pcm4_aux_stream pcm4_handover pcm4_projection pcm4_screen_receiver pcm4_ready pcm4_identity pcm4_projection_runtime"
        ),
        flags,
        ["-lsocket"],
        opt="-O0",
    )
    lib = native(
        "pcm4_airplay_hook pcm4_crypto pcm4_identity pcm4_arm_hook pcm4_autostart pcm4_command audi_alt111/alt111_control audi_alt111/alt111_resync audi_alt111/alt111_video pcm4_video_output"
    )
    build(
        "libpcm4-carplay.so",
        lib + [S / "qnx_cache.c"],
        flags + ["-DPCM4_STAGE6_DB"],
        ["-lsocket"],
        opt="-O0",
        shared=True,
    )


if __name__ == "__main__":
    build_all()
