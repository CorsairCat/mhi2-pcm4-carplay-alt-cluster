#!/bin/sh
# Rebuild the shipped cluster renderer (pcm4-projection-runtime) from this
# folder and check it against the released sha256 values. One build per
# firmware family: cn (MU0815, MU0816, MU0818), eu (MU1394, MU1101), us (MU1476,
# MU1502). The families differ only in pcm4_profile.h (profiles/<family>.h;
# the copy in this folder is the US one).
#
# Compiler: arm-unknown-nto-qnx6.5.0eabi-gcc 8.5.0 from
# https://github.com/luka-dev/qnx65-armv7-toolchain (tools/setup_qnx_debian.sh
# builds it in Docker). Run inside that image, from any folder:
#
#   sh native/build-shipped.sh OUT [hd|legacy]
#
# legacy: the 0.6.9-0.7.6 renderers (958 stream 240x256 drawn 1:1), checked
# byte for byte against the released files.
# hd (default): the 0.7.7 source (958 stream 480x512 scaled into the 240x256
# window). The released 0.7.7 renderers were made by patching the 0.6.9 binary
# and encode the constant 480 differently (mov #480 as 0x78 ror 30, GCC emits
# 0x1e ror 28): same instructions, different bytes, so hd prints the hashes only.
set -eu
out=${1:?usage: build-shipped.sh OUT [hd|legacy]}
mode=${2:-hd}
here=$(cd "$(dirname "$0")" && pwd)
cc=${PCM4_QNX_CC:-arm-unknown-nto-qnx6.5.0eabi-gcc}
common="-O0 -std=c99 -Wall -Wextra -Werror -Wno-misleading-indentation -marm -mfloat-abi=softfp -static-libgcc -Inative"
case $mode in
hd) want_cn=; want_eu=; want_us= ;;
legacy)
    want_cn=eb1f1e6a002cb587e3c295e3dab6fd79cbd0e5b2f35020f1de2bb4dc07d83301
    want_eu=1d347b1711d72032485edc6ec60377541d829c20715d10e1d414b3b6427d13da
    want_us=c8e71b7bd380e687c778761535f3d4de222b6e16a9b17a22a84df4d068990db2 ;;
*) echo "mode must be hd or legacy" >&2; exit 2 ;;
esac
mkdir -p "$out"; out=$(cd "$out" && pwd)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
fail=0
for family in cn eu us; do
    rm -rf "$work/src"; mkdir -p "$work/src"; cp -R "$here" "$work/src/native"
    cp "$work/src/native/profiles/$family.h" "$work/src/native/pcm4_profile.h"
    if [ "$mode" = legacy ]; then
        sed -e 's/^#define PCM4_CAYENNE_STREAM_WIDTH 480u$/#define PCM4_CAYENNE_STREAM_WIDTH 240u/' \
            -e 's/^#define PCM4_CAYENNE_STREAM_HEIGHT 512u$/#define PCM4_CAYENNE_STREAM_HEIGHT 256u/' \
            "$here/pcm4_cluster_display.h" > "$work/src/native/pcm4_cluster_display.h"
    fi
    mkdir -p "$out/runtime/$family"
    (cd "$work/src" && "$cc" $common native/pcm4_mu1476_display.c native/pcm4_nv_binding.c \
        native/pcm4_aux_stream.c native/pcm4_handover.c native/pcm4_projection.c \
        native/pcm4_screen_receiver.c native/pcm4_ready.c native/pcm4_identity.c \
        native/pcm4_projection_runtime.c -lsocket -o "$out/runtime/$family/pcm4-projection-runtime")
    eval want=\$want_$family
    got=$(sha256sum "$out/runtime/$family/pcm4-projection-runtime" | cut -d' ' -f1)
    if [ -z "$want" ]; then echo "BUILT runtime-$family $got"
    elif [ "$got" = "$want" ]; then echo "OK   runtime-$family $got"; else echo "DIFF runtime-$family $got (want $want)"; fail=1; fi
done
"$cc" --version | head -1 > "$out/compiler.txt"
exit $fail
