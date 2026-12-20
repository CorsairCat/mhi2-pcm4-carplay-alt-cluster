#!/bin/sh
# r5 wired turn-by-turn build (QNX 6.5 ARMv7), run on home in the pcm4 toolchain image:
#   tree: native/ = wireless-us/iap2/{pcm4_iap2_rgd*.c,*.h,pcm4_mm_ipod_launch.c,rgd.exports.map}
#         hook/   = the A21 hook tree (pcm4-cn-a21/hook/hook: framework/, routeguidance/)
#   sudo -n docker run --rm --network none --user "$(id -u):$(id -g)" -v "$PWD":/src -w /src \
#       pcm4-qnx65-armv7:8.5-rust-mu1476 sh build-rgd.sh
# Host tests: see test_pcm4_iap2_rgd.c.
set -eu
cc=arm-unknown-nto-qnx6.5.0eabi-gcc
common="-O0 -std=gnu99 -Wall -Wextra -Werror -Wno-misleading-indentation -marm -mfloat-abi=softfp -static-libgcc -Inative -Ihook"
mkdir -p out
# The shared route-guidance sources are compiled unchanged (warnings there are not ours).
"$cc" -O0 -std=gnu99 -marm -mfloat-abi=softfp -fPIC -Ihook -c hook/routeguidance/rgd_hook.c -o out/rgd_hook.o
"$cc" -O0 -std=gnu99 -marm -mfloat-abi=softfp -fPIC -Ihook -c hook/routeguidance/rgd_tlv.c -o out/rgd_tlv.o
"$cc" -O0 -std=gnu99 -marm -mfloat-abi=softfp -fPIC -Ihook -c hook/framework/iap2_protocol.c -o out/iap2_protocol.o
"$cc" $common -fPIC -shared native/pcm4_iap2_rgd.c native/pcm4_iap2_rgd_core.c \
    out/rgd_hook.o out/rgd_tlv.o out/iap2_protocol.o -Wl,--version-script=native/rgd.exports.map -Wl,-z,now -lsocket -o out/libpcm4-iap2-rgd.so
"$cc" $common native/pcm4_mm_ipod_launch.c native/pcm4_iap2_rgd_core.c -o out/pcm4-mm-ipod
"$cc" --version > out/compiler.txt
sha256sum out/libpcm4-iap2-rgd.so out/pcm4-mm-ipod > out/native.sha256
