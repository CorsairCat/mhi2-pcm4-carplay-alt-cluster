# Wired CarPlay (Alt Screen) sources

- `installer/` (was `stage6/`): GEM install, restore and status scripts, the settings database (`Stage6Settings`), safe-area configuration, the wired card packers (`tools/package-v043.py` builds wired v0.4.3 to v0.4.7) and their tests.
- `settings-page/` (was `stage7/`): the CAR > CarPlay settings page (`Stage7Page`), its class patcher, tests and the v0.4.x page builds (`v043/`).

The wired hook's shared headers (`pcm4_db_snapshot.h`, `pcm4_safe_area.h`) are in `../native/`.

Names that ship on cards or on the unit are unchanged, because released cards, upgrades and Restore stock depend on them: the `stage6-*` / `stage7-*` GEM actions, the `pcm4-tests/stage6` and `stage7` card folders (mapped to `pcm4ac-kit/wired/` from 0.7.0 by `wireless-us/wired_names.py`), the `Stage6*` / `Stage7*` Java classes and the jar and library file names. The build host also keeps its `pcm4-project/stage6` and `stage7` folders; `settings-page/tools/build-all-home.sh` maps them. The `tools/v043-*.patch` files are diffs against the v0.4.2 tree and keep its `stage6/` paths.
