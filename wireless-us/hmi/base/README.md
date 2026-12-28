# Base-jar classes

The add-on jar (`pcm4-cluster-addon.jar`) is built by `../us/build-region-hmi.sh`
from a pinned base jar: the v0.4.2 wired add-on (input name `stage7.jar`).
`../../wired_names.py jar` gives the base jar's classes their on-unit names;
this folder holds their sources under those names.

| File | In the jar | Built |
| --- | --- | --- |
| `Pcm4acSettings.java` | `local.pcm4.Pcm4acSettings*`: settings store worker (cluster profile, safe area, options) | recompiled by every build; byte-identical to the base jar's class |
| `Pcm4acStorageProbe.java`, `Pcm4acScreenProbe.java` | probes the patched hooks call | as in the base jar |
| `de/audi/tghu/storage/Pcm4acFlush.java` | settings flush helper | as in the base jar |
| `PatchSettings.java` | adds the `StorageAccess` constructor hook to the bridge add-on | build tool (ASM) |
| `PatchPage.java` | adds the `CarScreenFactory`/`ScreenWidget` hooks for the settings page | build tool (ASM) |
| `PatchFactoryFor.java` | 0.7.20: a profile's add-on from the shipped US add-on, with `CarScreenFactory` rebuilt by `PatchPage` from that firmware's own stock class (MU1022: trip page differs) | build tool (ASM) |
| `Pcm4acSettingsTest.java` | host test of the settings worker | test |

The bridge classes the base jar starts from are in `../../../hmi/`. Until 0.7.19
these files lived in `wired/` under development names (`Stage6Settings`,
`Stage6Probe`, `Stage7Probe`, `PCM4Stage6Flush`, `PatchStage6`, `PatchStage7`).

Test (Java 8, `-cp` the region's `addon.jar:stock.jar` plus the compiled classes):
`java -Xverify:all local.pcm4.Pcm4acSettingsTest SCRATCH_DIR` (SCRATCH_DIR must not exist).
