#!/bin/sh
# Run INSIDE the QNX 6.5 toolchain container from the original-source checkout.
# Does not execute any target binary or load vendor libraries.
set -eu
cd "$(dirname "$0")/.."
compiler=${PCM4_QNX_CC:-arm-unknown-nto-qnx6.5.0eabi-gcc}
reader=${PCM4_QNX_READELF:-arm-unknown-nto-qnx6.5.0eabi-readelf}
mkdir -p controlled-test/bin qnx-out
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -marm -mfloat-abi=softfp \
    -static-libgcc native/pcm4_sd_probe.c -o controlled-test/bin/sdprobe.exe
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -marm -mfloat-abi=softfp \
    -static-libgcc native/pcm4_shell_tools.c -lsocket -o controlled-test/bin/pcm4tools.exe
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -marm -mfloat-abi=softfp \
    -static-libgcc -fPIC -shared native/pcm4_diag_stdio.c -lc -o controlled-test/bin/diag-stdio.so
"$compiler" --version >qnx-out/compiler.txt
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -marm -mfloat-abi=softfp \
    -static-libgcc -Icontrolled-test/src controlled-test/src/pcm4_mu1476_display.c \
    controlled-test/src/pcm4_nv_binding.c controlled-test/src/render_test.c \
    -o controlled-test/bin/pcm4-render-test
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -marm -mfloat-abi=softfp \
    -static-libgcc -Inative native/pcm4_mu1476_display.c tests/test_pcm4_display.c \
    -o qnx-out/display-mock-test
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -marm -mfloat-abi=softfp \
    -static-libgcc -Inative native/pcm4_mu1476_display.c native/pcm4_aux_stream.c \
    native/pcm4_handover.c native/pcm4_projection.c native/pcm4_screen_receiver.c native/pcm4_ready.c native/pcm4_crypto.c tests/test_pcm4_projection.c \
    -o qnx-out/projection-mock-test
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -marm -mfloat-abi=softfp \
    -static-libgcc -fPIC -shared -Inative tests/mock_nvss_library.c -o qnx-out/mock.so
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -marm -mfloat-abi=softfp \
    -static-libgcc -DPCM4_MOCK_MISSING_CLOSE -fPIC -shared -Inative \
    tests/mock_nvss_library.c -o qnx-out/missing.so
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -marm -mfloat-abi=softfp \
    -static-libgcc -Inative native/pcm4_mu1476_display.c native/pcm4_nv_binding.c \
    tests/test_pcm4_binding.c -o qnx-out/binding-mock-test
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -Wno-misleading-indentation -marm -mfloat-abi=softfp \
    -static-libgcc -Inative native/pcm4_mu1476_display.c native/pcm4_nv_binding.c \
    native/pcm4_aux_stream.c native/pcm4_handover.c native/pcm4_projection.c \
    native/pcm4_screen_receiver.c native/pcm4_ready.c native/pcm4_identity.c \
    native/pcm4_projection_runtime.c -lsocket -o qnx-out/pcm4-projection-runtime
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -Wno-misleading-indentation -marm -mfloat-abi=softfp \
    -static-libgcc -fPIC -shared -Inative native/pcm4_airplay_hook.c native/pcm4_crypto.c \
    native/pcm4_identity.c native/pcm4_arm_hook.c native/pcm4_autostart.c native/pcm4_command.c native/audi_alt111/alt111_control.c native/audi_alt111/alt111_resync.c native/audi_alt111/alt111_video.c native/pcm4_video_output.c -lsocket -o qnx-out/libpcm4-carplay.so
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -Wno-misleading-indentation -Wno-unused-function \
    -marm -mfloat-abi=softfp -static-libgcc -Inative native/pcm4_crypto.c native/pcm4_identity.c \
    native/pcm4_arm_hook.c native/audi_alt111/alt111_resync.c native/audi_alt111/alt111_video.c native/pcm4_video_output.c tests/test_pcm4_hook.c -lsocket -o qnx-out/hook-mock-test
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -marm -mfloat-abi=softfp \
    -static-libgcc -Inative native/pcm4_identity.c native/pcm4_verify.c -o qnx-out/pcm4-verify
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -marm -mfloat-abi=softfp \
    -static-libgcc -DPCM4_COMMAND_TEST -Inative native/pcm4_command.c native/audi_alt111/alt111_control.c tests/test_pcm4_command.c -o qnx-out/command-mock-test
"$compiler" -O0 -std=c99 -Wall -Wextra -Werror -marm -mfloat-abi=softfp \
    -static-libgcc -Inative tests/test_pcm4_arm_hook.c -o qnx-out/arm-hook-mock-test
for binary in controlled-test/bin/diag-stdio.so controlled-test/bin/sdprobe.exe controlled-test/bin/pcm4tools.exe controlled-test/bin/pcm4-render-test qnx-out/display-mock-test \
    qnx-out/projection-mock-test qnx-out/binding-mock-test qnx-out/mock.so qnx-out/missing.so \
    qnx-out/pcm4-projection-runtime qnx-out/libpcm4-carplay.so qnx-out/hook-mock-test qnx-out/pcm4-verify \
    qnx-out/command-mock-test qnx-out/arm-hook-mock-test; do
    "$reader" -h -l -d -A "$binary" >"qnx-out/$(basename "$binary").elf.txt"
done
sha256sum controlled-test/bin/pcm4-render-test qnx-out/pcm4-projection-runtime qnx-out/pcm4-verify qnx-out/*-test qnx-out/*.so >qnx-out/SHA256SUMS
echo 'Cross-compilation complete. Target execution and display mapping remain unverified.'
