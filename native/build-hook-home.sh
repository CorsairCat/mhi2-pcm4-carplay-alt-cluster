#!/bin/bash
# Build the Alt Screen hook libpcm4-carplay.so on home: one library for wired
# and wireless and every profile (shared.conf alt_screen_lib; each region's
# wired_lib must be the same file). Built from native/ with PCM4_STAGE6_DB
# (settings snapshots from the HMI). Host test: tools/test_pcm4_wired_hook.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
tar -cf - native | ssh home 'mkdir -p ~/dev/pcm4-qnx-toolchain/pcm4-wired-hook; tar -xf - -C ~/dev/pcm4-qnx-toolchain/pcm4-wired-hook'
ssh home 'bash -s' <<'REMOTE'
set -euo pipefail
cd "$HOME/dev/pcm4-qnx-toolchain"
image=$(cat image-tag.txt)
mkdir -p pcm4-wired-hook/out
sudo -n docker run --rm --network none --read-only --cap-drop ALL \
 --security-opt no-new-privileges --tmpfs /tmp:rw,nosuid,nodev,size=128m \
 --user "$(id -u):$(id -g)" --mount "type=bind,src=$PWD/pcm4-wired-hook,dst=/src" \
 "$image" sh -c '
set -eu
arm-unknown-nto-qnx6.5.0eabi-gcc -O0 -std=c99 -Wall -Wextra -Werror -Wno-misleading-indentation \
 -DPCM4_STAGE6_DB -marm -mfloat-abi=softfp -static-libgcc -fPIC -shared -Inative \
 native/pcm4_airplay_hook.c native/pcm4_crypto.c native/pcm4_identity.c native/pcm4_arm_hook.c \
 native/pcm4_autostart.c native/pcm4_command.c native/audi_alt111/alt111_control.c \
 native/audi_alt111/alt111_resync.c native/audi_alt111/alt111_video.c native/pcm4_video_output.c \
 -lsocket -o out/libpcm4-carplay.so
arm-unknown-nto-qnx6.5.0eabi-readelf -h -l -d -A out/libpcm4-carplay.so > out/wired-hook.elf.txt
sha256sum out/libpcm4-carplay.so
'
REMOTE
mkdir -p private/releases/wired-hook-build
scp home:dev/pcm4-qnx-toolchain/pcm4-wired-hook/out/libpcm4-carplay.so \
 home:dev/pcm4-qnx-toolchain/pcm4-wired-hook/out/wired-hook.elf.txt private/releases/wired-hook-build/
