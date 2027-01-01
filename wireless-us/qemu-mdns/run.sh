#!/bin/sh
# 0.8.4 wireless_runtime / mdns_probe regression on QNX 6.5 in QEMU (run on home).
#
#   sh run.sh UNIT_DIR BUILD_DIR WORK_DIR
#
# UNIT_DIR: files taken from a unit image and the QNX 6.5 sysroot, never kept
#   in this repository: libc.so.3 libsocket.so.3 libdns_sd.so.1 procnto-smp
#   startup-virt devc-serdebug io-pkt-v6-hc libstartup.a, and the shipped
#   pcm4ac-mdnsd (shared.conf mdnsd_wireless).
# BUILD_DIR: the wireless_runtime and mdns_probe under test.
# WORK_DIR: a new, empty folder for the image and the log.
#
# Cases (test_mdns_runtime.c): A no stall; B the MU1101 0.8.4-rc2 boot 2 stall
# (responder stopped 1.5 s the moment its socket appears); C a 5 s stall;
# D a stall past the 8 s deadline, then a normal start; E the socket and pid
# file of a SIGKILLed responder; F1 a hung responder an earlier runtime started;
# F2 a hung responder it did not start; G the pid file names another program;
# H the responder hangs after start (health probes, bootstrap kept).
set -eu
unit=$1 build=$2 work=$3 here=$(cd "$(dirname "$0")" && pwd)
[ -d "$work" ] && [ -z "$(ls -A "$work")" ] || { echo "WORK_DIR must be an empty folder"; exit 2; }
for f in libc.so.3 libsocket.so.3 libdns_sd.so.1 procnto-smp startup-virt devc-serdebug io-pkt-v6-hc libstartup.a pcm4ac-mdnsd; do
    cp "$unit/$f" "$work/"
done
cp "$build/wireless_runtime" "$build/mdns_probe" "$here/test_mdns_runtime.c" "$here/slowmdns.c" "$here/image.build" "$work/"
cd "$work"
sudo -n docker run --rm --network none --platform=linux/amd64 -v "$PWD":/w -w /w qnx65-armv7-toolchain:8.5 sh -c "
  T=/opt/qnx650/target/qnx6/armle-v7
  arm-unknown-nto-qnx6.5.0eabi-gcc -std=gnu99 -Os -Wall -o test_mdns_runtime test_mdns_runtime.c &&
  arm-unknown-nto-qnx6.5.0eabi-gcc -std=gnu99 -Os -Wall -o slowmdns slowmdns.c &&
  export MKIFS_PATH=/w:\$T/boot/sys:\$T/bin:\$T/sbin:\$T/usr/bin:\$T/usr/sbin:\$T/lib:\$T/usr/lib:\$T/lib/dll &&
  mkifs image.build ifs.bin && chown $(id -u):$(id -g) ifs.bin test_mdns_runtime slowmdns"
timeout 420 qemu-system-arm -M virt -m 512 -cpu cortex-a15 \
    -device loader,file="$PWD/ifs.bin",addr=0x40200000,force-raw=on,cpu-num=0 \
    -display none -serial stdio -monitor none < /dev/null > qemu.log 2>&1 &
qemu=$!
i=0
while [ $i -lt 200 ] && ! grep -q -a "QNXRUN-END" qemu.log; do sleep 2; i=$((i + 1)); done
kill "$qemu" 2>/dev/null || :
sed -n '/QNXRUN-START/,/=== done/p' qemu.log | grep -a -v 'mDNSResponder:'
grep -q -a '=== done fails=0' qemu.log
