#!/usr/bin/env python3
"""Build wired v0.4.3 from the verified v0.4.2 cards: cluster profile switch
and the 0.6.8 settings page.

Changed: the hook and renderer (byte-identical v0.4.2 sources plus the cluster
profile), the HMI add-on JARs (Stage6Settings cluster key; in stage7 the
0.6.8 page without wireless items plus the Cluster display row), the action
routes and three GEM entries. Standard stays the default and behaves as
v0.4.2. No wireless parts.

--release v0.4.4 builds the same card with the 0.4.4 page JAR (row
descriptions applied once the page is connected: v0.4.3 could show the
settings rows without their subtitles on the first visit).

--release v0.4.5 is v0.4.4 with one hook change: the Cayenne 958 profile
advertises the same physical size as the standard cluster (110 x 110 mm)
instead of the proportional 59 x 63 mm. Runtime, JARs and Standard unchanged.

--release v0.4.6 is v0.4.5 with the Cayenne 958 safe area inside the round
dial (CAYENNE_SAFE, which must match PCM4_CAYENNE_SAFE_* of the hook build)
and the 0.6.10 row subtitles (two plain labels) in the settings page JAR.

--release v0.4.7 is v0.4.6 with the 0.6.11 page JAR only: the CAR-list entry
subtitle as two plain labels too, and subtitle heights following the line
count as the stock MultiLine (no empty line under a one-line subtitle)."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "wireless-us"))
from combine_cn import checked_card, write_card
from package import digest

BASE = ROOT / "private/releases/v0.4.2"
REGIONS = {"cn-k0816-mu0815": "cn", "eu-k5126-mu1394": "eu", "us-mu1476": "us"}
OLD, NEW = "v0.4.2", "v0.4.3"
# v0.4.6 Cayenne safe area (x, y, w, h); keep equal to PCM4_CAYENNE_SAFE_*.
CAYENNE_SAFE = (56, 25, 128, 206)
BINARIES = {"libpcm4-carplay.so": "libpcm4-carplay-stage6.so",
            "pcm4-projection-runtime": "pcm4-projection-runtime"}
JARS = {"stage6": "stage6.jar", "stage7": "stage7.jar"}
ACTIONS = (("status", "Cluster profile - status"),
           ("standard", "Cluster profile - Standard 448 (default)"),
           ("cayenne", "Cluster profile - Cayenne 958 (240x256)"))
ROUTES = b"""  stage6-cluster-profile-status)
    echo 'Cluster profile (CAR > CarPlay settings > Cluster display, or GEM).'
    echo 'Saved profile, as published by the PCM settings service:'
    if [ -f "$prefix/tmp/pcm4-cluster-profile" ];then cat "$prefix/tmp/pcm4-cluster-profile";else echo 'Not published yet: Standard 448 (default) is used';fi
    echo 'Last advertised profile (diagnostic record):'
    if [ -f "$prefix/tmp/pcm4-cluster-profile-active" ];then cat "$prefix/tmp/pcm4-cluster-profile-active";else echo 'No CarPlay connection since PCM start';fi
    echo 'Standard 448: the full 448 x 448 cluster map, for every car except the one below.'
    echo 'Cayenne 958 (240x256): only for a Cayenne 958.2 retrofit whose cluster shows'
    echo 'the stock map in its top-left 240 x 257 corner. Experimental; not vehicle-tested.'
    echo 'A change applies at the next CarPlay connection.' ;;
  stage6-cluster-profile-standard|stage6-cluster-profile-cayenne)
    verify_current;request setting "${1#stage6-}"
    echo 'Saved through database service. Disconnect and reconnect CarPlay, or restart PCM, to apply.' ;;
"""
README = """## Cluster profile (Cayenne 958.2 retrofit)

CAR > CarPlay settings > **Cluster display** (or GEM > Cluster profile)
selects how the cluster CarPlay map is advertised. **Standard** (448, the
default) is unchanged from v0.4.2 and is right for every car whose cluster
shows the full 448 x 448 map. **Cayenne 958** is only for a Cayenne 958.2
retrofit whose cluster shows the stock map in its top-left 240 x 257 corner
(the stock HMI's own Cayenne variant): CarPlay is then advertised as
240 x 256 with the stock Cayenne visible area (32,17) 186 x 211 and drawn
1:1 in that corner, one row shorter than the stock map. It is experimental
and not yet vehicle-tested. The choice is saved in the PCM settings database
like the other cluster options and applies at the next CarPlay connection
(disconnect and reconnect, or restart PCM). **Cluster profile - status**
shows the saved and the last advertised profile. Choose Standard to undo.

The CarPlay settings page is the one from the wireless 0.6.8 release
without its wireless items: the stock System settings cockpit with its own
fade, the dial preview of the cluster view (hidden while a choice popup is
open), immediate repaint after a save, and labels in English, German, French,
Italian, Spanish and Chinese.

"""


def replace_once(data, old, new):
    if data.count(old) != 1:
        raise ValueError(f"Expected one occurrence of {old!r}")
    return data.replace(old, new)


def update_full(files, stage, binaries, jar):
    folder = f"pcm4-tests/{stage}/full"
    manifest, mode = files[f"{folder}/manifest"]
    rows, replaced = [], {}
    for line in manifest.decode().splitlines():
        name, target, permission, expected, original = line.split("|")
        if name in BINARIES or name == "pcm4-cluster-addon.jar":
            data = jar if name == "pcm4-cluster-addon.jar" else binaries[name]
            old = files[f"{folder}/{name}"][0]
            if digest(old) != expected:
                raise ValueError(f"{folder}/{name} differs from its manifest")
            files[f"{folder}/{name}"] = (data, files[f"{folder}/{name}"][1])
            expected = digest(data)
            replaced[target] = expected
        rows.append("|".join((name, target, permission, expected, original)))
    if len(replaced) != 3:
        raise ValueError(f"{folder}: expected both binaries and the add-on JAR in the manifest")
    new_manifest = ("\n".join(rows) + "\n").encode()
    files[f"{folder}/manifest"] = (new_manifest, mode)
    sums, sums_mode = files[f"{folder}/SHA256SUMS"]
    lines = []
    for line in sums.decode().splitlines():
        checksum, name = line.split("  ", 1)
        if name in files_in(folder, files):
            checksum = digest(files[f"{folder}/{name}"][0])
        lines.append(f"{checksum}  {name}")
    files[f"{folder}/SHA256SUMS"] = (("\n".join(lines) + "\n").encode(), sums_mode)
    return digest(new_manifest), replaced


def files_in(folder, files):
    return {name[len(folder) + 1:] for name in files if name.startswith(folder + "/")}


def add_menu(files, region_mode):
    name = "esd/Launcher-sda0.esd"
    menu, mode = files[name]
    anchor = (b'    value sys 1 0x0100 "/net/mmx/fs/sda0/esd/scripts/pcm4-stage6-safe-custom.sh"\n'
              b'    label "Safe area - APPLY custom.conf"\n')
    blocks = b"".join(
        b'\nscript\n    value sys 1 0x0100 "/net/mmx/fs/sda0/esd/scripts/pcm4-stage6-cluster-profile-%s.sh"\n'
        b'    label "%s"\n' % (action.encode(), label.encode()) for action, label in ACTIONS)
    if b"\r\n" in menu:
        if menu.replace(b"\r\n", b"").count(b"\n"):
            raise ValueError("Mixed menu line endings")
        anchor, blocks = anchor.replace(b"\n", b"\r\n"), blocks.replace(b"\n", b"\r\n")
    files[name] = (replace_once(menu, anchor, anchor + blocks), mode)
    for action, _ in ACTIONS:
        script = ("#!/bin/sh\n/bin/sh /net/mmx/fs/sda0/pcm4-tests/stage6/entry.sh "
                  f"stage6-cluster-profile-{action}\n").encode()
        files[f"esd/scripts/pcm4-stage6-cluster-profile-{action}.sh"] = (script, region_mode)


def package(destination, bindir, hmidir, regions):
    destination.mkdir(exist_ok=True)
    checksums = []
    for slug, short in REGIONS.items():
        if short not in regions:
            continue
        stem = f"pcm4-{slug}-wired-alt-screen"
        files = checked_card(BASE / f"{stem}-{OLD}-sd.zip")
        record_name = "pcm4-tests/stage6/BUILD_RECORD.json"
        record = json.loads(files[record_name][0])
        menu = files["esd/Launcher-sda0.esd"][0].decode()
        if (record.get("release") != OLD or "wireless" in menu.lower() or
                any(name.startswith("pcm4-wireless/") for name in files)):
            raise ValueError(f"Unexpected wired card for {slug}")
        binaries = {name: (bindir / short / built).read_bytes() for name, built in BINARIES.items()}
        manifests, jars, rows = {}, {}, []
        for stage in ("stage6", "stage7"):
            jars[stage] = (hmidir / short / JARS[stage]).read_bytes()
            manifests[stage], replaced = update_full(files, stage, binaries, jars[stage])
            rows += sorted(replaced.items())
        registry_name = "pcm4-tests/stage6/known-variants.manifest"
        registry, registry_mode = files[registry_name]
        additions = "".join(dict.fromkeys(f"{target}|{value}\n" for target, value in rows
                                          if f"{target}|{value}".encode() not in registry))
        files[registry_name] = (registry + additions.encode(), registry_mode)
        # The setting is a database key (Stage6Settings), written like every
        # other cluster setting through the worker's request path.
        action, mode = files["pcm4-tests/stage6/action.sh"]
        action = replace_once(action, b"  stage6-db-status) verify_current;request status '' ;;\n",
                              ROUTES + b"  stage6-db-status) verify_current;request status '' ;;\n")
        files["pcm4-tests/stage6/action.sh"] = (action, mode)
        add_menu(files, files["esd/scripts/pcm4-stage6-safe-status.sh"][1])
        layout = ("0.6.8 settings page (cockpit, own fade, masked dial previews, save "
                  "repaint, popup topmost) without wireless items, plus Cluster display")
        if NEW != "v0.4.3":
            layout += "; row subtitles applied once connected (v0.4.4)"
        if NEW in ("v0.4.6", "v0.4.7"):
            layout += "; row subtitles as two plain labels (v0.4.6, from 0.6.10)"
        if NEW == "v0.4.7":
            layout += "; entry subtitle as two plain labels, subtitle height by line count (v0.4.7, from 0.6.11)"
        cluster = ("standard (default, unchanged 448x448) | cayenne "
                   "(240x256 at 0,0 of output 0, visible area 32,17,186,211; experimental)")
        native = ("byte-identical rebuild of the v0.4.2 hook and renderer "
                  "plus native/pcm4_cluster_display.h")
        if NEW in ("v0.4.5", "v0.4.6", "v0.4.7"):
            cluster = cluster.replace("; experimental)", "; 110x110 mm physical like standard; experimental)")
            native = ("v0.4.4 hook with the cayenne physical size left at the full 110x110 mm; "
                      "renderer byte-identical to v0.4.4")
        if NEW in ("v0.4.6", "v0.4.7"):
            cluster = cluster.replace("visible area 32,17,186,211", "safe area %d,%d,%d,%d inside the dial ellipse" % CAYENNE_SAFE)
            native = native.replace("; renderer", " and the cayenne safe area %d,%d %dx%d inside the dial; renderer" % CAYENNE_SAFE)
        record.update(release=NEW, stage6_manifest_sha256=manifests["stage6"],
                      stage6_full_manifest_sha256=manifests["stage6"],
                      stage7_manifest_sha256=manifests["stage7"],
                      stage7_full_manifest_sha256=manifests["stage7"],
                      stage6_jar_sha256=digest(jars["stage6"]), stage7_jar_sha256=digest(jars["stage7"]),
                      stage7_layout=layout,
                      stage7_locale="PCM HMI language; German, French, Italian, Spanish, Simplified Chinese, "
                      "Traditional Chinese and English fallback",
                      cluster_profile_store="PCM settings database key 1295253507 (Stage6Settings), "
                      "published to /tmp/pcm4-cluster-profile",
                      cluster_profile=cluster, native_base=native)
        files[record_name] = ((json.dumps(record, indent=2) + "\n").encode(), files[record_name][1])
        for name in ("README-INSTALL.md", "pcm4-tests/stage6/COMPLETE_INSTALL.md"):
            data, mode = files[name]
            doc = data.decode()
            header, rest = doc.split("\n", 1)
            doc = replace_once(header, OLD, NEW) + "\n" + rest
            text = README if NEW == "v0.4.3" else README.replace(
                "Italian, Spanish and Chinese.\n", "Italian, Spanish and Chinese. v0.4.4: every row shows its\n"
                "description on the first visit (v0.4.3 could show the rows without them\n"
                "until the page was opened again).\n")
            if NEW in ("v0.4.5", "v0.4.6", "v0.4.7"):
                text = replace_once(text, "Choose Standard to undo.\n", "Choose Standard to undo.\n\n"
                                    "v0.4.5: the Cayenne 958 profile now advertises the same physical size\n"
                                    "as the standard cluster (110 x 110 mm).\n")
            if NEW in ("v0.4.6", "v0.4.7"):
                text = replace_once(text, "with the stock Cayenne visible area (32,17) 186 x 211 and drawn",
                                    "with the safe area (%d,%d) %d x %d inside the round dial and drawn" % CAYENNE_SAFE)
                text = replace_once(text, "as the standard cluster (110 x 110 mm).\n", "as the standard cluster (110 x 110 mm).\n"
                                    "v0.4.6: the Cayenne 958 safe area is kept inside the round dial\n"
                                    "(%d,%d %d x %d); the settings rows show their descriptions as plain\n"
                                    "text lines (fixes empty descriptions on the first visit).\n" % CAYENNE_SAFE)
            if NEW == "v0.4.7":
                text = replace_once(text, "text lines (fixes empty descriptions on the first visit).\n",
                                    "text lines (fixes empty descriptions on the first visit).\n"
                                    "v0.4.7: settings page and CAR-list entry descriptions have no empty\n"
                                    "line below a one-line text, and the CarPlay settings entry description\n"
                                    "no longer disappears.\n")
            doc = replace_once(doc, "## Install with PCM native UI\n", text + "## Install with PCM native UI\n")
            files[name] = (doc.encode(), mode)
        for name, (data, _) in files.items():
            if name.startswith("pcm4-wireless/") or (name.endswith(".jar") and b"local/pcm4/Stage7Page$Flags" in data):
                raise ValueError(f"Wireless part in the wired card: {name}")
        output = destination / f"{stem}-{NEW}-sd.zip"
        write_card(files, output)
        checksums.append(f"{digest(output.read_bytes())}  {output.name}\n")
    sums = destination / "SHA256SUMS.txt"
    old = sums.read_text() if sums.exists() else ""
    keep = [line for line in old.splitlines(keepends=True) if not any(line.endswith(c.split("  ", 1)[1]) for c in checksums)]
    sums.write_text("".join(keep + checksums))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("bindir", type=Path, help="Folder with cn/, eu/, us/ build outputs")
    parser.add_argument("hmidir", type=Path, help="Folder with cn/, eu/, us/ stage6.jar and stage7.jar")
    parser.add_argument("--region", action="append", choices=sorted(set(REGIONS.values())))
    parser.add_argument("--release", default="v0.4.3", choices=("v0.4.3", "v0.4.4", "v0.4.5", "v0.4.6", "v0.4.7"))
    args = parser.parse_args()
    NEW = args.release
    package(args.output, args.bindir, args.hmidir, set(args.region or REGIONS.values()))
