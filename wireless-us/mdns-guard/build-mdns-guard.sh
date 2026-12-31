#!/bin/sh
# 0.8.2 wired mDNS guard (QNX 6.5 ARMv7), run on home in the pcm4 toolchain image:
#   sudo -n docker run --rm --network none --user "$(id -u):$(id -g)" -v "$PWD":/src -w /src \
#       pcm4-qnx65-armv7:8.5-rust-mu1476 sh build-mdns-guard.sh
# Host test: cc -DGUARD_TEST test_pcm4_mdns_guard.c && ./a.out
set -eu
cc=arm-unknown-nto-qnx6.5.0eabi-gcc
mkdir -p out
"$cc" -O2 -std=gnu99 -Wall -Wextra -Werror -marm -mfloat-abi=softfp -static-libgcc -fPIC -shared \
    -fvisibility=hidden pcm4_mdns_guard.c -Wl,--version-script=mdns-guard.exports.map -Wl,-z,now \
    -o out/libpcm4-mdns-guard.so
"$cc" --version > out/compiler.txt
sha256sum out/libpcm4-mdns-guard.so > out/native.sha256
