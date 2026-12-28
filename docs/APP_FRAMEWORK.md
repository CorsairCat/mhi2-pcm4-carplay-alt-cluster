# PCM4 app framework (0.8.0, Java apps)

The app framework lets small, separately built apps show a page on the PCM
screen from the CarPlay settings page. This first version runs **Java apps
only**, inside the PCM's own screen software (IBM J9, Java 1.4). It adds
nothing to the CarPlay hook, the wireless daemon, the SI adapter, the renderer
or the cluster path: those binaries stay byte for byte as in 0.7.20.

Every app starts **off**. Nothing of an app is loaded until the user opens it.

## Where it is

| Part | Path |
|---|---|
| Host API (what an app compiles against) | `wireless-us/hmi/apps/api/local/pcm4/api/` |
| Core (list, loader, runner, watchdog, view) | `wireless-us/hmi/apps/core/` (`local.pcm4.Pcm4acApps*`) |
| Apps row on the settings page | `wireless-us/hmi/Pcm4acPage.java` (row 14, before Version) |
| First app: Car app | `wireless-us/hmi/apps/carapp/` |
| Build (add-on jars + car app) | `wireless-us/hmi/apps/build-apps.sh` |
| Root side (GEM actions, keeper requests) | `wireless-us/pcm4ac-apps.sh` |
| Host tests | `hmi/apps/tests/Pcm4acAppsTest.java`, `hmi/apps/carapp/tests/`, `wireless-us/test_apps.sh` |

## Using it in the car

1. Install CarPlay from the card as usual.
2. GEM → **PCM4_CarPlay_Advanced → Apps - install or update from card**. The
   card's apps (here: Car app) are copied to `/mnt/persist/pcm4-apps/`, and
   each `app.jar`'s sha256 goes on the allow list.
3. CarPlay settings → **Apps**. The list shows each app with On/Off. Switch the
   app on, then select it to open it. **Back** returns to the list, then to the
   settings page.

Other GEM items: **Apps - status**, **Apps - switch all off** / **switch all on
again** (kill switch), **Apps - remove all**. **Restore stock** (GEM or the
restore card) also removes every app, its settings and its data.

An SD card with an empty file `pcm4-apps-off.txt` in its root switches every app
off for as long as that boot runs (no GEM needed).

## Writing an app

An app is a folder with two files:

- `app.jar`: the classes (Java 1.4 bytecode, major 48, no generics or
  autoboxing; only `java.*` and `local.pcm4.api.*` are visible) and its own
  resources (for example PNGs).
- `app.properties` (at most 4096 bytes, UTF-8):

```
id=carapp                     [a-z][a-z0-9-]{0,23}, equals the folder name
name=Car app                  name.de=, name.fr=, name.it=, name.es=, name.zh_CN=, name.zh_TW=, name.ja=, name.ru=
version=1.0.0
api=1                         Host API level
type=java                     native apps are not supported yet
entry=local.pcm4.carapp.CarApp   a public class with a public no-argument constructor, implements App
needs=vehicle,settings,log,surface   (vehicle, storage, settings, log, surface)
families=cn,us                optional
mus=MU1476,MU1101             optional: only on these MUs
setting.units.values=auto,metric,imperial    up to 6 settings, 2-8 values each
setting.units.default=auto
setting.units.name=Units      + .de= ... per language
setting.units.labels=As PCM,Metric,Imperial  + .de= ... per language
```

Settings rows appear in the app's list menu and cycle through their values;
the app reads them with `Settings.get` and hears changes through
`Settings.Listener`.

### Host API level 1

| Part | What |
|---|---|
| `App` | `start(Host)`, `onShow(Surface)`, `onHide()`, `stop()` |
| `Host` | `level()`, `has(part)`, `appId()`, `language()`, `units()`, `vehicle()`, `log()`, `storage()`, `settings()` |
| `Vehicle` | 16 signals (speed, gear, recommended gear, cruise, range, outside temperature, standstill, reverse, selector, 6 doors/lids, low beam); `valid`, `get` (NaN when not valid), `listen(listener, 1..4 Hz)` |
| `Log` | `log(level, text)`: 20 lines per 10 s; text is cut to ASCII, 160 characters, and VIN- or MAC-like runs are replaced by `#` |
| `Storage` | `read`, `write`, `delete`: 16 files, 16 KB each, 64 KB per app |
| `Settings` | `get(key)`, `listen` |
| `Surface` | 800×410 page: `addText`, `addPicture` (PNG ≤ 256 KB), `setText`, `setColor`, `setPicture`, `setVisible`, `setTitle`, `commit`, `setInput` |
| `Input` | `touch(action, x, y)`, `turn(steps)` (rotary: `has("input.rotary")` is false in level 1) |

`vehicle()` and `storage()` throw `UnsupportedOperationException` when the
manifest does not list the need.

### Limits and the watchdog

Each app runs on its own thread; every call into the app is timed.

| Rule | Value |
|---|---|
| Loading (`start`) | 10 s |
| Any other call | 2 s (input 1 s) |
| Opening needs free heap | 8 MB (`Runtime.maxMemory - used`); stock heap is 60 MB |
| Stopped when free heap falls under | 3 MB (not counted as a failure) |
| Unloaded after it was left | 60 s after its page was hidden (opening it again loads it again) |
| Failures before the app is switched off | 2 in a row (throw, timeout, load error) |
| Settled | an app open for 30 s is settled; if the PCM restarts while an app is open and not yet settled, the app is switched off at the next boot (why=crash) |

A clean session (opened and closed with no failure) resets the failure count.
An app that was switched off by a rule shows why in the list; switching it on
again resets the count.

A stuck app thread cannot be killed on J9: the core stops calling it, drops its
page and class loader, and switches the app off. The thread stays until the
next restart.

## Files on the unit

The screen software only reads `/mnt/persist`. Every change goes as a request
line in `/tmp/pcm4ac-apps-request`, which the root keeper
(`pcm4ac-iap2-align.sh`, every 5 s) checks and applies with `pcm4ac-apps.sh
keep`:

```
enabled ID 0|1 [WHY]   fails ID N   open ID STAMP   settled ID STAMP   closed ID
set ID KEY VALUE       put ID NAME SEQ               del ID NAME        end
```

A file with any other line, or without the last `end`, is ignored whole. Only
apps whose folder exists get state or data.

```
/mnt/persist/pcm4-apps/<id>/app.properties, app.jar
/mnt/persist/pcm4-apps/allowed.list          "<sha256> <id>" per app (install only)
/mnt/persist/pcm4-apps/off                   kill switch
/mnt/persist/pcm4-apps/state/<id>.conf       enabled=, fails=, why=
/mnt/persist/pcm4-apps/state/<id>.settings   KEY=VALUE
/mnt/persist/pcm4-apps-data/<id>/<name>      Storage
/tmp/pcm4ac-apps.log                         app and core log (numbers and lengths only)
/tmp/pcm4ac-apps-health                      core health lines
```

The keeper runs only with wireless CarPlay installed. On a wired-only install
(Alt Screen only) the list, on/off and settings work for the current boot and
are lost at the next restart.

## Card layout

The card carries the apps under `pcm4-wireless/apps/` (not in
`payload.sha256`, so **Install or upgrade CarPlay** does not install them):

```
pcm4-wireless/apps/apps.sha256         "<sha256>  <id>/app.jar" and "<sha256>  <id>/app.properties"
pcm4-wireless/apps/<id>/app.jar
pcm4-wireless/apps/<id>/app.properties
pcm4-wireless/apps/remove.list         optional: ids to remove
```

`package_region.py` takes them from `shared.conf` (`apps=` a folder with
`apps.sha256`, `apps_sha256=` its sha256; both empty: no apps on the card).

## Building

On home (Docker):

```
BASE_CN=... BASE_US=... BASE_MU1022=...      last shipped addon-callback.jar of each family
STOCK_CN=... STOCK_US=... STOCK_MU1022=...   converted lsd.jxe jars
ASM=dir-with-asm-9.7-jars
bash wireless-us/hmi/apps/build-apps.sh wireless-us/hmi OUT [cn] [us] [mu1022]
```

Per family the add-on is the shipped base jar with `Pcm4acPage`,
`Pcm4acPage$Panel` and `Pcm4acPage$Text` recompiled and the `Pcm4acApps*` and
`local/pcm4/api/*` classes added; every other entry stays byte-identical
(`OUT/<family>/diff.txt`). The core is compiled a second time with the stock
jar as the only boot class path, so a Java API the unit's J9 lacks fails the
build. `build-region-hmi.sh` (the canonical chain) compiles the same sources;
its output matches the incremental jar entry for entry.

The car app is built once (`OUT/apps/`) and is the same for every family.

## Not in this version

Native apps (runner process), the home-screen widget, the display layer and
cluster output for apps (DESIGN.md §8/§9) are not part of 0.8.0.
