# Experimental PCM 4.1 Panamera 971 port for CN POG24 MU1102

**Draft / experimental port.** This directory adapts the JP POG24 MU1102 Panamera 971 port (PRs #42, #43, #44) and wired iAP2 reassembly fix (PR #48) to China-market `MHI2_CN_POG24_P1102` (`MU1102`, `HW 055`). It is submitted as a Draft PR without duplicating those open PR commits so maintainers can review the CN-specific deltas and converge JP/CN under a shared `pog24` structure once those PRs land.

No vendor binaries, OEM JARs, generated SD images, or private logs are included.

## Target vehicle & status

| Field | Value |
| --- | --- |
| Model | 2020 Porsche Panamera (971.1) |
| Region | China (`CN`) |
| SW Train | `MHI2_CN_POG24_P1102` |
| MU Version | `1102` |
| Hardware | `055` |
| Equipment | 360 camera, no HUD |

### Verified on target vehicle

* Permanent wireless CarPlay installation (`package=full`).
* Instrument cluster map renders cleanly with no black borders.
* 360 camera exit automatically recovers the CarPlay screen without manual `MEDIA -> CarPlay` cycling.
* Baidu Maps renders lane-level guidance on both main display and cluster.

### Known open items

* Two-finger pinch-to-zoom on `0x15a284` `dio_manager` firmware is fixed in PR #53 (`DIO_FILL_RETURN_ER`). The pinned `v0.8.5-rc3` base release (`BASE_SHA` = `5b5ebd2d...`) ships the pre-#53 `libcarplay_hook.so`; like upstream and PR #44, `card/build_cards.py` does not cross-compile `libcarplay_hook.so`. On top of `v0.8.5-rc3`, pass `CN1102_HOOK_SO=/path/to/libcarplay_hook.so` (and optionally `CN1102_HOOK_SHA256`) to inject a locally rebuilt hook into the CN overlay. Using a newer upstream base release containing PR #53 will require updating `BASE_SHA` (and baseline checks) in `card/build_cards.py` first.
* Steering-wheel scroll wheel map zoom on the cluster still needs target testing with Apple Maps / additional logs.

## Design summary

* Uses stock CN `smartphone_integrator` (`cbd88a4c...`, MU1302 `+0x10` layout with `handler_event=0x130050` and `REARM_POST` at `0x18136c`) and stock CN `dio_manager` (`6595dfe6...`) for wired CarPlay; wireless runtime reuses the car-proven `MU1101` `dio_manager` (`17bde898...`).
* HMI package (`CNPage.java.in`, `build_hmi.py`) adapts the PGen2 menu, settings, pairing, and `JPRecovery` camera-exit screen self-recovery to the CN `lsd.jxe` export.
* Card builder (`card/build_cards.py`) builds both the universal SD card and the manual recovery card on top of `v0.8.5-rc3` with zero overlap between common files and profile overlays, `factory.sha256` staging verification, `region=cn1102` promotion checks, `select.sh` `awk` exit-code guard, and legacy plugin conflict detection.
* `card/test_card.py` and `card/test_supervisor.py` run offline end-to-end sandbox checks for installation, repeated `select.sh` invocations, negative guards, trial promotion, supervisor recovery, and byte-exact restore.

## Dependencies

This Draft PR expects:

* Open PR #42 (wireless CarPlay sessions & reconnect)
* Open PR #43 (Panamera 971 cluster maps & CAR settings)
* Open PR #44 (local build for universal SD card & supervisor)
* Open PR #48 (wired iAP2 fragment reassembly fix)
* PR #54 (standalone CN `POG24 MU1102` patcher support & `region-select.sh` `awk` exit guard)
* PR #53 (standalone `pinch.c` `DIO_FILL_RETURN_ER` fix for two-finger pinch-to-zoom)

## Reproduce host checks

Use a private directory outside the repository for `CN1102_LAB` and set `EXPORT_DIR` to your own unit collector export.

```sh
export CN1102_LAB=/path/to/private/lab
export EXPORT_DIR="$CN1102_LAB/export"
export CN1102_JXE="$EXPORT_DIR/lsd.jxe"
python3 -B ports/cn1102/build_hmi.py
python3 -B ports/cn1102/test_hmi.py
python3 -B ports/cn1102/test_native.py "$EXPORT_DIR" "$CN1102_LAB/.tools" --loopback
```

Optional SD card build (`python3 -B ports/cn1102/card/build_cards.py`) resolves the repository root from the script location and honors:

| Variable | Default | Purpose |
| --- | --- | --- |
| `CN1102_LAB` | `~/cn1102-build` | Private working directory for toolchains, releases, and build outputs |
| `EXPORT_DIR` | `$CN1102_LAB/export` | Unit collector export directory |
| `CN1102_OUT` | `$CN1102_LAB/out` | Output directory for generated SD card ZIPs |
| `CN1102_BASE_ZIP` | `$CN1102_LAB/private/releases/pcm4-wireless-carplay-v0.8.5-rc3-universal-sd.zip` | Path to the pinned `v0.8.5-rc3` base universal SD archive (`BASE_SHA` must be updated in `build_cards.py` to move to a newer base release) |
| `CN1102_HOOK_SO` | unset | Optional path to a rebuilt 32-bit ARM LE `ET_DYN` `libcarplay_hook.so` (e.g. including PR #53); validated for ELF structure/segments/markers and injected into the CN overlay only |
| `CN1102_HOOK_SHA256` | unset | Optional expected 64-hex SHA-256 digest checked against `CN1102_HOOK_SO` |
| `CN1102_EXTRA_LOAD_JAR` | unset | Optional extra `load.jar` accepted alongside stock `load.orig` |

All card-builder invariants use explicit `require()` checks (raising `RuntimeError`) instead of `assert`, so checks remain active even under `python3 -O`. Both output archives and their `.sha256` sidecars are written to `.tmp` files, fully verified, and only then atomically replaced via `os.replace()`; a failed build cleans up temporary files without deleting previously verified outputs.
