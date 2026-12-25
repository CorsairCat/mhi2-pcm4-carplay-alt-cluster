#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
run_dir=$(mktemp -d "${TMPDIR:-/tmp}/pcm4-runtime.XXXXXXXX")
trap 'rm -rf "$run_dir"' EXIT HUP INT TERM
cc=${PCM4_CC:-cc}
runtime_libs='-ldl -pthread'
common='-std=c99 -Wall -Wextra -Werror -Wno-misleading-indentation -DPCM4_HOST_TEST -Inative -fsanitize=address,undefined'
$cc $common native/audi_alt111/alt111_control.c native/audi_alt111/alt111_resync.c tests/test_pcm4_audi_core.c -o "$run_dir/audi-core-test"
"$run_dir/audi-core-test"
$cc $common tests/test_pcm4_arm_hook.c -o "$run_dir/arm-hook-test"
"$run_dir/arm-hook-test"
$cc $common native/pcm4_command.c native/audi_alt111/alt111_control.c tests/test_pcm4_command.c $runtime_libs -o "$run_dir/command-test"
$cc $common tests/test_pcm4_zoom.c -o "$run_dir/zoom-test"
"$run_dir/zoom-test"
"$run_dir/command-test"
$cc $common tests/test_pcm4_autostart.c -o "$run_dir/autostart-test"
"$run_dir/autostart-test"
$cc $common native/audi_alt111/alt111_video.c tests/test_pcm4_video_output.c $runtime_libs -o "$run_dir/video-output-test"
"$run_dir/video-output-test"
$cc $common -Wno-unused-function native/pcm4_crypto.c native/pcm4_identity.c \
    native/pcm4_arm_hook.c native/audi_alt111/alt111_resync.c native/audi_alt111/alt111_video.c native/pcm4_video_output.c tests/test_pcm4_hook.c $runtime_libs -o "$run_dir/hook-test"
"$run_dir/hook-test"
$cc $common native/pcm4_mu1476_display.c native/pcm4_nv_binding.c native/pcm4_aux_stream.c \
    native/pcm4_handover.c native/pcm4_projection.c native/pcm4_screen_receiver.c \
    native/pcm4_ready.c native/pcm4_identity.c native/pcm4_projection_runtime.c $runtime_libs -o "$run_dir/runtime"
$cc -std=c99 -Wall -Wextra -Werror -Wno-misleading-indentation -DPCM4_HOST_TEST -Inative -shared -fPIC \
    tests/mock_nvss_library.c -o "$run_dir/mock.so"
python3 tests/test_pcm4_runtime.py "$run_dir/runtime" "$run_dir/mock.so"
python3 tests/test_pcm4_reconnect.py "$run_dir/runtime" "$run_dir/mock.so"
python3 tests/test_pcm4_partial_frame.py "$run_dir/runtime" "$run_dir/mock.so"
python3 tests/test_pcm4_shell_supervisor.py "$run_dir/runtime" "$run_dir/mock.so"

$cc -std=c99 -Wall -Wextra -Werror -Wno-misleading-indentation -fPIC -shared native/pcm4_identity.c -o "$run_dir/identity.so"
python3 tests/test_pcm4_identity.py "$run_dir/identity.so"
