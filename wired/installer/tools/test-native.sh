#!/bin/sh
set -eu
cd "$(dirname "$0")/../../.."
run_dir=$(mktemp -d "${TMPDIR:-/tmp}/pcm4-stage6-tests.XXXXXXXX")
trap 'rm -rf "$run_dir"' EXIT HUP INT TERM
clang -std=c99 -Wall -Wextra -Werror -Wno-unused-function -DPCM4_HOST_TEST -Inative \
 -fsanitize=address,undefined native/pcm4_crypto.c native/pcm4_identity.c native/pcm4_arm_hook.c \
 native/audi_alt111/alt111_resync.c native/audi_alt111/alt111_video.c native/pcm4_video_output.c \
 wired/installer/tests/test_stage6_hook.c -o "$run_dir/stage6-hook-test"
"$run_dir/stage6-hook-test"
