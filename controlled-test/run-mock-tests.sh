#!/bin/sh
# These programs use only original in-memory/synthetic NvSS implementations.
# They do not load vehicle NvSS or request any physical display output.
set -eu
[ "$(uname -s)" = QNX ] || { echo 'Run this stage on the QNX unit.' >&2; exit 2; }
cd "$(dirname "$0")"
base=$PWD/bin/qnx-mocks
echo "Stage0 test revision: r8-menu20 (Audi control/reconnect; synthetic listeners)"
echo 'RUN 1/6: display-mock-test'
"$base/display-mock-test"
echo 'RUN 2/6: projection-mock-test'
"$base/projection-mock-test"
echo 'RUN 3/6: hook-mock-test'
"$base/hook-mock-test"
echo 'RUN 4/6: command-mock-test'
"$base/command-mock-test"
echo 'RUN 5/6: arm-hook-mock-test'
"$base/arm-hook-mock-test"
echo 'RUN 6/6: binding-mock-test'
"$base/binding-mock-test" "$base/mock.so" "$base/missing.so"
echo 'PASS: QNX mock stages. No real video decode, HMI switch or display tested.'
