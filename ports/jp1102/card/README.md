# JP MU1102 universal SD builder · 日规 MU1102 通用卡构建

**实验性开发工具，仅限本地构建。** 请使用已包含 #41 的上游代码，并合入更新后的 #42、#43。适用范围为 Panamera 971、日规 PCM 4.1、MHI2_JP_POG24_P1102、HW 055，已有原厂有线 CarPlay 和匹配的宽屏组件。车型或 MU 版本相同不足以确认兼容。构建器不会激活授权或安装宽屏组件。请勿分享生成的卡包、备份、固件、配置、日志或 JAR。

**Experimental local developer build.** Use a checkout containing merged #41 and the updated #42 and #43.
The target is Panamera 971, Japanese PCM 4.1, MHI2_JP_POG24_P1102, HW 055, with functioning factory
wired CarPlay and the matching widescreen component already present. This builder provides no activation
or widescreen installation. An MU number alone cannot establish compatibility. No change to the default release job.

## Inputs · 本地准备

Use Python 3.12, Git, Clang, sh, shasum and a **fresh private lab outside the checkout**, on a path without
spaces. The tested build host is Apple Silicon macOS. Provision the following locally.

* Follow the [JP port instructions](../README.md) for the JXE converter, ASM, OSGi, Java 8 and SI headers.
  The RGI source checkout at `.tools/rgi` is mandatory here. Use commit `a76f46935a3047b9b3c1928cd58731a80218fbf7`.
* Use the unmodified [upstream v0.8.4-rc2 universal archive](https://github.com/CorsairCat/mhi2-pcm4-carplay-alt-cluster/releases/tag/v0.8.4-rc2),
  `pcm4-wireless-carplay-v0.8.4-rc2-universal-sd.zip`. The builder checks its exact SHA-256 and inner file list.
* Set `JP1102_EXPORT` to your complete stock collector export, including the original program files,
  libraries, JXE, startup script, packet filter files, iAP2 configuration, result.txt and
  `tree/mnt/app/eso/hmi/lsd/jars/g24cp.jar`. Set `JP1102_APP` to the corresponding extracted app volume
  containing `eso/telephone/start-ap.sh`. Keep these inputs and all output files private.
* Provide the [QNX ARMv7 toolchain](https://github.com/luka-dev/qnx65-armv7-toolchain/tree/baa45224f18ae6b13c2e9c77c6663bb8181eb6a1)
  checkout at `.tools/qnx65`, Zig 0.13.0 at `.tools/llvm/ziglang/zig` and pyelftools 0.32 in `.tools/elf`.
* Use an isolated preconfigured QNX Rust port. The expected prefix is `.tools/rust082/tool` with
  `bin/rustc`, `bin/cargo` and rust-src from nightly-2026-07-21 (87e5904f5).
  Set up the [std port](https://github.com/luka-dev/qnx65-armv7-toolchain/tree/baa45224f18ae6b13c2e9c77c6663bb8181eb6a1/rust)
  in that isolated toolchain. Its Cargo home is `.tools/rust082/cargo`. It must resolve the locked daemon
  and build-std dependencies offline, including the port's matching libc sources. The build does not
  download packages, install compilers or patch the host's Rust installation.

按上表在仓库外准备独立构建目录和本机导出。工具链须事先就绪，Rust 依赖须支持离线编译。
请先设置下列变量，再在仓库根目录执行。两个回环测试依次使用本机 TCP 19810。

## Build and test · 构建与测试

```sh
set -eu
: "${JP1102_LAB:?fresh private lab}" "${JP1102_EXPORT:?stock collector directory}"
: "${JP1102_APP:?extracted app volume}" "${UNIVERSAL_ZIP:?upstream universal ZIP}"
export JP1102_LAB JP1102_EXPORT JP1102_APP
export JP1102_JXE="$JP1102_EXPORT/lsd.jxe"
python3 -B ports/jp1102/card/assemble.py "$UNIVERSAL_ZIP"
python3 -B ports/jp1102/test_hmi.py
python3 -B ports/jp1102/test_native.py "$JP1102_EXPORT" "$JP1102_LAB/.tools" --loopback
python3 -B ports/jp1102/card/test_card.py "$UNIVERSAL_ZIP"
python3 -B ports/jp1102/card/test_supervisor.py
```

The output directory is `$JP1102_LAB/private/cards`. The build starts from a pinned archive. It shares
the upstream layouts only after checking the inputs. Modified common files become separate overlays,
so each original profile still materializes its original program tree. The JP overlay uses the local
stock filters with the upstream CarPlay anchor and the original USB receiver. The experimental wired
arrow bridge and HUD are excluded. The full 29-row manifest includes optional checks for installed
files. No identity is inferred from the head unit name.

## Wireless recovery and startup · 无线恢复与启动顺序

* `supervisor.sh.in` runs inside the JP runtime. After an unexpected exit it checks the install, manual pause history, SI socket, live processes, USB nodes and two consecutive packet-filter readbacks. It can relaunch its own runtime at most twice. A single resident iPod process is eligible only after the supervisor saw one USB node and then a complete matching teardown sequence twice. It never terminates a factory iPod process or edits the device list.
* The HMI and supervisor exchange a boot-local owner token. The gate excludes a restart while the user is disconnecting. The daemon consumes a valid hold for that phone on start. Missing, inconsistent or rotated evidence blocks the corresponding recovery path.
* CarPlay before navigation is off by default. The keeper persists the selection. On the next eligible PCM boot, the launcher checks the matching build and startup file and uses the reordered resource derived from the local JXE. If a check fails, PCM keeps the original startup directory. Video bundling retains this JP card's default and changes at hotspot startup. The default post-association delay follows upstream at 1 s.
* 控制服务退出后先检查本次行程的手动暂停、USB 节点、进程和连续两次防火墙回读。只有确认原厂已释放设备才会重启自己的服务，最多两次。保留原厂 iPod 进程和设备列表。
* “CarPlay 早于导航”默认关闭。选择会保存，下次符合条件的 PCM 启动时生效。启动文件校验失败时沿用原厂目录。视频聚合沿用本日规卡的默认值，修改后在下次热点启动时生效。

## Bench acceptance · 台架验收

1. Keep the two archives on **separate clean cards**. Neither requests automatic logging or restoration.
   `experimental-universal.zip` uses the upstream GEM menu. Verify that only `jp1102` matches.
   Stop on a mismatch. Restore any older trial with its matching recovery card first.
2. On JP use the recovery backup action before installation. **Install or upgrade CarPlay** only accepts
   a clean stock state on this port and requires a verified SD backup. Other JP menu actions are limited
   to verification, backup, status and restore. No WLAN coding, reboot action or alternative install.
3. The next boot is one wireless trial. With USB unplugged, pair in CAR. A stable media session must
   pass three consecutive polls and a final live check before persistence. Without confirmation the
   following boot dispatches the factory USB services. That fallback leaves staged files in place.
4. Check wireless video, audio, touch, guidance, map zoom, manual disconnect, USB takeover and reconnection
   in the lab. If a service repeatedly starts, stop the test and inspect status.
5. On the matching unit, `jp1102-manual-restore.zip` exposes only verification, status and manual
   **Restore stock CarPlay files**. The restore needs the intact on-unit recovery files. Keep the SD backup.
   Never mix the archives, use a different unit's backup or distribute either generated ZIP.

两份压缩包须分卡使用。安装前确认只有日规配置匹配并成功备份，旧测试版须先用对应恢复卡还原。
安装后首次启动不接 USB，在 CAR 中配对。连续三次媒体检查和最终复核通过后才保存无线模式。
验证失败时，再下一次启动使用原厂 USB 服务，暂存文件仍在。需完整卸载时，用匹配的手动恢复卡，
确认配置后选择恢复原厂文件。该操作依赖仍然完整的机内备份。两张卡均未预置自动日志或自动恢复请求。

Tests use temporary file trees, the host-built checksum verifier, a stub filter checker, simulated
process/media receipts and local sockets. Actual QNX boot, radio behavior, screen output, phone
acceptance and restore on hardware remain unverified for this build. Treat all generated artifacts
as bench-only. 当前构建仅通过主机模拟验证，尚未完成实车验收。
