#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
tar -cf - native stage6/native | ssh home 'mkdir -p ~/dev/pcm4-qnx-toolchain/pcm4-stage6-project; tar -xf - -C ~/dev/pcm4-qnx-toolchain/pcm4-stage6-project'
ssh home 'bash -s' <<'REMOTE'
set -euo pipefail
cd "$HOME/dev/pcm4-qnx-toolchain"
image=$(cat image-tag.txt)
mkdir -p pcm4-stage6-project/out
sudo -n docker run --rm --network none --read-only --cap-drop ALL \
 --security-opt no-new-privileges --tmpfs /tmp:rw,nosuid,nodev,size=128m \
 --user "$(id -u):$(id -g)" --mount "type=bind,src=$PWD/pcm4-stage6-project,dst=/src" \
 "$image" sh -c '
set -eu
arm-unknown-nto-qnx6.5.0eabi-gcc -O0 -std=c99 -Wall -Wextra -Werror -Wno-misleading-indentation \
 -DPCM4_STAGE6_DB -marm -mfloat-abi=softfp -static-libgcc -fPIC -shared -Inative \
 native/pcm4_airplay_hook.c native/pcm4_crypto.c native/pcm4_identity.c native/pcm4_arm_hook.c \
 native/pcm4_autostart.c native/pcm4_command.c native/audi_alt111/alt111_control.c \
 native/audi_alt111/alt111_resync.c native/audi_alt111/alt111_video.c native/pcm4_video_output.c \
 -lsocket -o out/libpcm4-carplay-stage6.so
arm-unknown-nto-qnx6.5.0eabi-readelf -h -l -d -A out/libpcm4-carplay-stage6.so > out/stage6-hook.elf.txt
sha256sum out/libpcm4-carplay-stage6.so
'
REMOTE
mkdir -p private/releases/stage6-db-build/native
scp home:dev/pcm4-qnx-toolchain/pcm4-stage6-project/out/libpcm4-carplay-stage6.so \
 home:dev/pcm4-qnx-toolchain/pcm4-stage6-project/out/stage6-hook.elf.txt private/releases/stage6-db-build/native/
