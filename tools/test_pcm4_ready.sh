#!/bin/sh
# Host-only syscall injection; no vehicle files or libraries.
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d "${TMPDIR:-/tmp}/pcm4-ready.XXXXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
cc=${PCM4_CC:-cc}
flags='-std=c99 -Wall -Wextra -Werror -Wno-misleading-indentation -fsanitize=address,undefined -Inative'
$cc $flags -Dopen=pcm4_test_open -Dwrite=pcm4_test_write -Dclose=pcm4_test_close \
    -Dunlink=pcm4_test_unlink -Drename=pcm4_forbidden_rename -Dmkdir=pcm4_forbidden_mkdir \
    -c native/pcm4_ready.c -o "$work/ready.o"
$cc $flags tests/test_pcm4_ready.c "$work/ready.o" -o "$work/test"
"$work/test" "$work/marker"
