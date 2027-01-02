#!/usr/bin/env python3
"""Build a combined wireless CarPlay SD card for one region from shared parts.

    package_region.py --region all OUTPUT.zip            (universal card, the release)
    package_region.py --region mu1476 OUTPUT.zip
    package_region.py --region mu0815 OUTPUT.zip [--compare A21.zip]
    package_region.py --region all --activate PROFILE UNIVERSAL.zip OUTPUT.zip

The universal card holds every region card's shared files once and each
region's own files under pcm4-select/profiles/<region>/; pcm4-select/select.sh
picks the profile on the unit by exact firmware identity (identity.manifest).

The card is the region base card (regions/<region>.conf: GEM shell, wired
payload, saved PF profiles, region SI image, stock dio_manager, airplay
profile) plus:
  - shared components (regions/shared.conf): wireless-daemon, the hook, the SI
    adapter, pcm4-vdata, pcm4-iap2-vehicle, pcm4-exlap-probe;
  - shared scripts from this directory (0.7.0: on-unit names start with
    pcm4ac-; upgrade, reset and Collect logs still read an older install's
    cn-* names through qnx-tools.sh installed_file);
  - region-built parts named in the region config: the grafted btstack, the
    HMI add-on jars and, where verified, the wireless Alt Screen library;
  - feature markers listed in the config, and pcm4-wireless/region.conf, the
    run-time subset of the config (label, train, switches).
Every input is pinned by sha256; the base card's factory identities must be
the ones in the config. See docs/REGION_PORTING.md.
"""
import argparse
import json
import re
from io import BytesIO
from pathlib import Path
from zipfile import ZipFile

from card_zip import checked_card, write_card
import startup_order
from gem_gate import gate_release_rule, gate_wireless_release
from package import HERE, SD, digest
from wired_names import FULL, KIT, OLD_NAME, gate_names, rename_tree, shell_text
from card_parts import (ADDON, BTDSI, BUSY, DAEMON, HOOK, PREFIX, RECORD, REGISTRY, SERVICE_MANAGER,
                        arm_elf, check_jar, helpers_for, replace_callback, shell_gate,
                        update_payload_manifest)

ROOT = HERE.parent
REGIONS = HERE / "regions"
VALUE = re.compile(r"^[A-Za-z0-9_./:+,@=$-]*$")
SHA = re.compile(r"^[0-9a-f]{64}$")
BT_LISTENER = "de/audi/app/bluetooth/core/BluetoothDSIListener.class"
# A21 r3 cluster map zoom (docs/REGION_PORTING.md): the stock class hooked in
# the HMI add-on, its helper, and the wired Alt Screen library rebuilt from
# each region's v0.4.2 tree plus the zoom worker.
COMBI = "de/audi/tghu/navi/app/cluster/CombiBAPListener.class"
# 0.6.12: NowPlaying evidence hooks (PatchSmi np-track/np-position/np-focus).
NP_TRACK = "de/audi/app/terminalmode/hmi/CurrentPlayingTrackHandler.class"
NP_FOCUS = "de/audi/app/terminalmode/combi/TerminalModeBapCombi$AudioStateListener.class"
SDS_LISTENER = "de/audi/app/sdsmanager/SDSHMIListener.class"   # 0.6.16 pairing window (voice key)
TEL_HANDLER = "de/audi/app/phone/core/terminalmode/TelTerminalModeHandler.class"   # 0.7.14 Bluetooth call flag
SOURCE_CONTROLLER = "de/audi/app/media/source/SourceController.class"   # 0.7.14 iPod hold (PatchSrc)
# 0.7.16: cluster song log (PatchNp): the cluster audio module and its focus handler.
NP_CLUSTER = ("de/audi/app/combi/bap/app/audio/AbstractAppConnectorAudio.class",
              "de/audi/app/combi/bap/app/audio/AudioApplicationInFocusHandler.class")
# 0.7.17: cluster skip into CarPlay, CN-family HMI (PatchSkip): the stock class
# that registers the listener, and the listener. Both or neither.
CARPLAY_SKIP = ("de/audi/app/terminalmode/combi/TerminalModeBapCombi.class",
                "local/pcm4/Pcm4acCarplaySkip.class")
# 0.7.21: the cluster audio module's tracker, CN-family HMI (PatchSkipTrack): without it
# the 0.7.17 listener never reached the cluster. Only together with CARPLAY_SKIP.
SKIP_TRACK = "de/audi/app/combi/bap/app/audio/ServiceManagerAudio.class"
# 0.7.19: the cluster's CarPlay source for a wireless session (PatchActivating): the stock
# listener that sends it and the helper. Both or neither.
CLUSTER_SOURCE = ("de/audi/app/terminalmode/combi/TerminalModeBapCombi$ActiveDeviceStateListener.class",
                  "local/pcm4/Pcm4acClusterSource.class")
# 0.6.15: boot audio hand-back (PatchBootAudio).
# 0.8.5: the three PatchNavi classes (route guidance while CarPlay owns navigation), all or none.
NAVI_GUARD = ("de/audi/app/terminalmode/NaviAppHandler.class", "de/audi/app/terminalmode/NaviAppHandler$1.class",
              "de/audi/app/terminalmode/statemachine/StateHandlerImpl.class")
LASTMODE = "de/audi/atip/startup/LastmodeHandler.class"
BOOT_AUDIO = "local/pcm4/Pcm4acBootAudio.class"
ZOOM_HELPER = "local/pcm4/ClusterZoom.class"
BRIDGE = "local/pcm4/ProjectionBridge.class"
WIRED_LIB = "libpcm4-carplay.so"
WIRED_LIB_PATH = "/mnt/app/root/pcm4-projection/libpcm4-carplay.so"
ZOOM_STRINGS = (b"changeMapZoomLevel", b"zoomDirection", b"/tmp/pcm4-cluster-zoom", b"cluster-zoom-invert")

REGION_KEYS = {
    "region", "label", "train", "mu", "card_name", "feature", "base_card", "base_card_sha256",
    "factory_btstack_sha256", "factory_si_sha256", "factory_si_known_patched_sha256",
    "factory_libairplay_sha256", "stock_dio_sha256", "wired_dio_sha256", "airplay_profile_sha256", "base_si_sha256", "region_si", "region_si_sha256", "si_layout", "si_handler_kick",
    "region_btstack", "region_btstack_sha256", "aac", "si_state18_release", "boot_audio_handback", "touch_second_finger",
    "spatial_audio", "iap2_align", "iap2_cfg", "iap2_cfg_stock_sha256", "iap2_driver_sha256", "hotspot_iface", "vdata_port",
    "alt_screen_wireless", "markers", "wired_lib", "wired_lib_sha256", "wired_lib_base_sha256",
    "wired_lib_known_sha256", "wired_runtime", "wired_runtime_sha256", "wired_runtime_base_sha256",
    "wired_runtime_known_sha256",
    "hmi_addon_jar", "hmi_addon_sha256", "hmi_extra_class",
    "hmi_known_addon_sha256", "identity_nvss_video_sha256", "identity_nvmedia_audio_sha256",
    "identity_mm_ipod_sha256", "identity_iap2client_sha256", "identity_libutil_sha256", "identity_lsd_jxe_sha256",
    # 0.8.5: the stock hmi_startup.json inside this profile's lsd.jxe, and the jxe's size.
    "hmi_startup_stock", "hmi_startup_stock_sha256", "identity_lsd_jxe_size",
}
SHARED_KEYS = {f"{name}{suffix}" for name in ("daemon", "vdata", "iap2_vehicle", "exlap_probe", "hook", "si_adapter",
                                               "alt_screen_lib", "iap2_rgd", "mm_ipod_launcher", "mdnsd_wireless",
                                               "wireless_runtime", "mdns_probe",
                                               "uaputl_5eac78c3", "uaputl_e0bf1966",
                                               "connman_040b5370", "connman_5995c1bb", "connman_1a0d8fcf")
               for suffix in ("", "_sha256")} | {"version"}
# Release version of the wireless card (MAJOR.MINOR.PATCH; 0.5.0 = the former
# A21 r6f; 0.8.0: an optional -rcN release-candidate suffix). Written to
# region.conf and the card READMEs; release files are named
# <card_name>-v<version>-sd.zip.
VERSION_RE = re.compile(r"[0-9]+\.[0-9]+\.[0-9]+(-rc[0-9]+)?")
# Written to the card as pcm4-wireless/region.conf and read by runtime.sh,
# boot.sh and collect-evidence.sh. No identifiers, only names and switches.
RUNTIME_KEYS = ("region", "label", "train", "mu", "si_layout", "aac", "si_state18_release", "boot_audio_handback",
                "touch_second_finger", "iap2_align", "alt_screen_wireless", "hotspot_iface", "vdata_port", "spatial_audio")
# Spatial audio (buffered media with 5.1 output) is offered only on a firmware
# whose receiver and dio_manager seams were checked (docs/SPATIAL_AUDIO_103.md):
# (factory_libairplay_sha256, stock_dio_sha256). The hook checks the receiver
# again at run time; the keeper and the settings page read spatial_audio from
# the card's region.conf.
SPATIAL_VERIFIED = {
    ("bd0fff7f7345d58493611d637bd6bce6362ca01d3b44c5be1e320c4f5c9c3c9c",
     "0d81a2180cc684a2ae4e448523815f094e3550f65f3780827f7b84be65e31706"),  # MU1476
}
SWITCHES = {
    "aac": ("auto",),
    "si_state18_release": ("on", "off"),
    "boot_audio_handback": ("on", "off"),
    "touch_second_finger": ("on", "off"),
    "spatial_audio": ("on", "off"),
    "iap2_align": ("on", "off"),
    "alt_screen_wireless": ("on", "off"),
    "si_layout": ("mu0815", "mu1476"),
}
# On-card name -> source in this directory. Shared by every region.
SCRIPTS = {
    "boot.sh": "boot.sh",
    "carplay.sh": "carplay.sh",
    "carplay-child.sh": "carplay-child.sh",
    "pcm4ac-crash-evidence.sh": "pcm4ac-crash-evidence.sh",
    "pcm4ac-firewall.awk": "pcm4ac-firewall.awk",
    "pcm4ac-firewall.rules": "pcm4ac-firewall.rules",
    "pcm4ac-firewall.sh": "pcm4ac-firewall.sh",
    # 0.7.3 hotspot: start-ap.sh overlay (video aggregation table) + Wi-Fi log.
    "pcm4ac-wifi-ap.sh": "pcm4ac-wifi-ap.sh",
    "pcm4ac-start-ap.sh": "pcm4ac-start-ap.sh",
    "pcm4ac-start-ap.stock": "pcm4ac-start-ap.stock",
    "collect-evidence.sh": "collect-evidence.sh",
    "entry.sh": "entry.sh",
    "identity-check.sh": "identity-check.sh",
    "manage.sh": "manage.sh",
    "promotion-check.sh": "promotion-check.sh",
    "pcm4-bootcard.sh": "pcm4-bootcard.sh",
    "qnx-tools.sh": "qnx-tools.sh",
    "runtime.sh": "runtime.sh",
    "saved-profiles.sh": "saved-profiles.sh",
    "saved-readback.sh": "promotion-check.sh",
    "saved-pf/pcm4-carplay-pf.conf": "pcm4ac-firewall.rules",
    # WLAN coding utility (GEM Advanced), stock persistence tools only.
    "wlan-coding.sh": "wlan-coding.sh",
    # 0.7.23: Reboot PCM (GEM Advanced), the stock IOC restart.
    "reboot.sh": "reboot.sh",
}
ALIGN = "pcm4ac-iap2-align.sh"
WIFI_AP_FILES = ("pcm4ac-wifi-ap.sh", "pcm4ac-start-ap.sh", "pcm4ac-start-ap.stock")
# 0.8.0: stock uaputl builds (first 8 hex digits of their sha256) with a patched copy.
UAPUTL_BUILDS = ("5eac78c3", "e0bf1966")
# 0.8.5-rc6: stock connectionmanager builds with the 40 MHz hotspot (MU0815,
# MU0816, MU0818) and their 20 MHz copies (gpl-source/patchers/connman_20mhz_patcher.py).
CONNMAN_BUILDS = ("040b5370", "5995c1bb", "1a0d8fcf")
# 0.8.5: the reordered start-up list and the lsd.jxe size it was made for (STARTUP_DIR).
STARTUP_LIST = "startup/hmi_startup.json"
STARTUP_SIZE = "startup/lsd.jxe.size"
START_AP_STOCK_SHA256 = "23efb658a8f734b10da67423ab72445db8555be38996527f45ece8b198e90f10"
# 0.6.5 boot-time restore (pcm4-bootcard.sh, pcm4-restore.txt on the SD card):
# the card-only restore files are installed under restore-kit/ so the restore
# runs from files on the unit alone. Copies of this card's own files.
BOOTCARD = "pcm4-bootcard.sh"
RESTORE_KIT = "restore-kit/"
RESTORE_KIT_WIRELESS = ("manage.sh", "carplay.sh", "factory.sha256", "saved-pf.sha256")
RESTORE_KIT_WIRED = ("wired/action.sh", "wired/complete.sh", "wired/known-variants.manifest",
                     "wired/full/manifest", "integration/install.sh", "integration/pcm4-verify", "pcm4tools.exe")
# Feature markers: informational, except pcm4ac-hmi-callback (the HMI helpers'
# enable switch), pcm4ac-media-receipt (manage.sh/runtime.sh session receipt),
# pcm4ac-native-pf-order (pcm4ac-firewall.sh) and pcm4ac-pairing-retry (runtime.sh,
# evidence). Texts are the CN A21 ones; the names are legacy.
MARKERS = {
    "pcm4ac-touch-name-popup": b"A20: car name via terminalmode Bluetooth and in-place HMI files, no CarPlay popup for a known wireless phone, second finger from dio_manager, shell commands the unit has, ignition/AP timeline evidence.\n",
    "pcm4ac-live-wifi-stop": b"RFCOMM handover never stops a live Wi-Fi receiver\n",
    "pcm4ac-stale-gone-forget": b"A20 r6: stale device-gone dropped, PCM delete forgets the phone, gear/range values, stamped daemon log, Bluetooth and Wi-Fi evidence\n",
    "pcm4ac-name-eap-dashboard-motion": b"A21: car name updated at each identification, opt-in car data app channel over wireless CarPlay, web dashboard, CarPlay settings switches, calibrated vehicle motion on by default, Wi-Fi driver evidence\n",
    "pcm4ac-aac-fallback": b"Voice-only wireless audio when the firmware has no AAC decoder; /info diagnostics.\n",
    "pcm4ac-alt-reconnect": b"Wireless Alt Screen via the paired stream-111 bridge; SI and daemon share the phone policy for Bluetooth reconnect.\n",
    "pcm4ac-drain-bound": b"Bound SI wireless drain and A9 evidence collection.\n",
    "pcm4ac-hmi-callback": b"Enable the CN Bluetooth callback for the active wireless trial.\n",
    "pcm4ac-boot-audio-handback": b"0.6.15: saved CarPlay audio left by a wireless session is handed back at boot and on the first CarPlay audio focus (HMI add-on).\n",
    "pcm4ac-hmi-evidence": b"Java 1.4 SMI hooks, WLAN CarPlay HMI transition fixes and a searchable payload directory.\n",
    "pcm4ac-hmi-settle": b"Delay wireless ACTIVATE until the HMI has discovered the phone; SMI evidence.\n",
    "pcm4ac-iap2-align": b"Car data (range, outside temperature, range warning, speed) to the iPhone over wired and wireless iAP2; wired config offers wireless CarPlay; wireless identity matches the wired one.\n",
    "pcm4ac-media-receipt": b"Require verified live wireless media for permanent install.\n",
    "pcm4ac-native-pf-order": b"Wait for the native CN network startup before querying live PF.\n",
    "pcm4ac-nvmedia-aac": b"Wireless AAC media via libnvmedia_audio.so; 30 s HMI activation wait.\n",
    "pcm4ac-pairing-retry": b"CN Bluetooth pairing retry trial.\n",
    "pcm4ac-popup-state18": b"Stock new-device popup for wireless phones with refusals handed to SI; SI finishes a wireless cleanup whose stop notification was lost; a newly paired phone gets the CarPlay Bluetooth probe.\n",
    "pcm4ac-stable-gps-touch": b"PCM4 teardown keeps the session alive until stock teardown returns; vehicle GPS layout check reads libutil; touch keeps stock ranges; slow boot-time Bluetooth probes.\n",
    "pcm4ac-vehicle-data": b"Vehicle data services: PVD2 snapshot, pcm4-vdata (TCP 28510 on the CarPlay Wi-Fi and EAP local.pcm4.vdata on the cable), EXLAP probe, opt-in PAGCD/PAACD motion for CarPlay.\n",
}
REQUIRED_MARKERS = {"pcm4ac-hmi-callback", "pcm4ac-media-receipt"}
MENU = "esd/Launcher-sda0.esd"
WRAPPERS = "esd/scripts/pcm4-"
REGION_DOCS = ("README.md", "README-INSTALL.md")
# 0.6.16: every card carries the log request (the log card's file), so a boot
# with the install card still in SD1 writes pcm4ac-kit/bootlogs/boot-NNNN/.
LOG_REQUEST = "pcm4-log.txt"

# v0.6.1 GEM: one PCM4_CarPlay screen of one-press actions (carplay.sh) and an
# Advanced screen. The card carries only the project trees and its two READMEs:
# the M.I.B. toolkit of the base card (apps/, config/, mod/, its esd/ screens
# and scripts) is not used by any project script and is left out.
GEM_MAIN = (
    ("pcm4-wireless-backup.sh", "backup", "Back up CarPlay recovery files"),
    ("pcm4-carplay-install.sh", "carplay-install", "Install or upgrade CarPlay (wired + wireless)"),
    ("pcm4-carplay-alt-only.sh", "carplay-alt-only", "Install Alt Screen only (wired CarPlay)"),
    ("pcm4-carplay-restore.sh", "carplay-restore", "Restore stock"),
)
GEM_ADVANCED = (
    ("pcm4-carplay-status.sh", "carplay-status", "Installed version and next step"),
    # 0.6.9 cluster profile (the wired card's GEM entries; Pcm4acSettings key).
    ("pcm4-cluster-profile-status.sh", "wired-cluster-profile-status", "Cluster profile - status"),
    ("pcm4-cluster-profile-standard.sh", "wired-cluster-profile-standard", "Cluster profile - Standard 448 (default)"),
    ("pcm4-cluster-profile-cayenne.sh", "wired-cluster-profile-cayenne", "Cluster profile - Cayenne 958 (240x256)"),
    ("pcm4-wireless-status.sh", "status", "Last action result"),
    ("pcm4-wireless-collect.sh", "collect", "Collect logs"),
    ("pcm4-wireless-firewall-restore.sh", "firewall-restore", "Restore factory firewall"),
    ("pcm4-wireless-sd-check.sh", None, "Verify SD1 writes"),
    # WLAN coding (the values of M.I.B. "wlan -a 1", stock pc tool; no M.I.B. on the card).
    ("pcm4-wlan-coding-status.sh", "wlan-status", "WLAN coding - status"),
    ("pcm4-wlan-coding-enable.sh", "wlan-enable", "Enable WLAN coding (then restart PCM)"),
    # 0.7.23: restart without holding the power button (reboot.sh).
    ("pcm4-reboot.sh", "reboot", "Reboot PCM (in 5 seconds)"),
)
REGION_CHECK = ("pcm4-region-check.sh", "check", "Check firmware profile")
SCREEN = "PCM4_CarPlay"
INTERLOCK = b"""    for path in "$prefix/mnt/app/root/pcm4-wireless" "$prefix/mnt/persist/pcm4-wireless" \\
                "$run/pcm4-wireless/active" "$run/pcm4-wireless/runtime.pid"; do
        [ ! -e "$path" ] && [ ! -L "$path" ] ||
            fail 'Reset wireless and restart PCM before changing the wired installation.'
    done
"""
ONE_PRESS = b"""    # v0.6.1: carplay.sh (PCM4_CARPLAY_ONE_PRESS) runs the wired step itself
    # in its install, upgrade and restore order, once this boot's wireless
    # runtime has stopped. Every other caller keeps the interlock.
    if [ "${PCM4_CARPLAY_ONE_PRESS-}" != 1 ] || [ -e "$run/pcm4-wireless/runtime.pid" ]; then
""" + b"".join(b"    " + line + b"\n" for line in INTERLOCK.splitlines()) + b"""    fi
"""


def gem_menu(version, title, region_check=False):
    """The GEM screens (CRLF lines, as GEM reads them)."""
    def item(script, label):
        return f'script\r\n    value sys 1 0x0100 "{SD}/esd/scripts/{script}"\r\n    label "{label}"\r\n\r\n'
    text = (f"# PCM4 CarPlay v{version} ({title}), written by package_region.py.\r\n"
            f"screen {SCREEN} main\r\n\r\n"
            f'keyValue\r\n    value String sys 0x00000000 0\r\n    label "CarPlay v{version} - {title}"\r\n'
            "    poll 0\r\n\r\n")
    text += "".join(item(script, label) for script, _, label in GEM_MAIN)
    text += f"screen {SCREEN}_Advanced {SCREEN}\r\n\r\n"
    text += "".join(item(script, label) for script, _, label in GEM_ADVANCED)
    if region_check:
        text += item(REGION_CHECK[0], REGION_CHECK[2])
    return text.encode()


def gem_wrapper(action):
    if action is not None and action.startswith("wired-"):
        # A wired action (pcm4ac-kit/wired/entry.sh), as the wired card's launchers.
        return f"#!/bin/sh\n/bin/sh {SD}/pcm4ac-kit/wired/entry.sh {action}\n".encode()
    if action is None:
        return f'#!/bin/sh\nexec /bin/sh "{SD}/pcm4ac-kit/sd-rw.sh"\n'.encode()
    return f'#!/bin/sh\nexec /bin/sh "{SD}/pcm4-wireless/entry.sh" {action}\n'.encode()


def gem_shell(files, version, title):
    """Keep the project trees; write the v0.6.1 menu and its wrappers."""
    for name in list(files):
        if not name.startswith(("pcm4ac-kit/", "pcm4-wireless/")) and name not in REGION_DOCS:
            del files[name]
    files[MENU] = (gem_menu(version, title), DATA)
    files[LOG_REQUEST] = ((HERE / LOG_REQUEST).read_bytes(), DATA)
    for script, action, _ in GEM_MAIN + GEM_ADVANCED:
        files[f"esd/scripts/{script}"] = (gem_wrapper(action), EXEC)
    name = "pcm4ac-kit/wired/complete.sh"
    body, mode = files[name]
    if body.count(INTERLOCK) != 1 or b"PCM4_CARPLAY_ONE_PRESS" in body:
        raise ValueError("The wired installer's wireless interlock has changed.")
    body = body.replace(INTERLOCK, ONE_PRESS)
    # 0.6.3: the full process list (pidin ar) holds the j9 command line (VIN,
    # IMSI). Keep it in RAM for the check and delete it; drop old SD copies.
    if body.count(PROCESS_LIST) != 1:
        raise ValueError("The wired installer's process check has changed.")
    files[name] = (body.replace(PROCESS_LIST, PROCESS_LIST_RAM), mode)
PROCESS_LIST = b"""            pidin ar > "$state/complete-processes.txt" || fail 'Cannot establish process state'
            while IFS= read -r line; do
                case "$line" in *pcm4-projection-runtime*|*pcm4-supervisor*|*pcm4-render-test*|*'/pcm4-projection/supervisor.sh'*|*pattern-context.sh*) active=1;;esac
            done < "$state/complete-processes.txt"
"""
PROCESS_LIST_RAM = b"""            rm -f "$state/complete-processes.txt"
            list=/tmp/pcm4-complete-processes.$$
            pidin ar > "$list" || { rm -f "$list"; fail 'Cannot establish process state'; }
            while IFS= read -r line; do
                case "$line" in *pcm4-projection-runtime*|*pcm4-supervisor*|*pcm4-render-test*|*'/pcm4-projection/supervisor.sh'*|*pattern-context.sh*) active=1;;esac
            done < "$list"
            rm -f "$list"
"""
EXEC = 0o100755 << 16
DATA = 0o100644 << 16


def load_conf(path, keys):
    conf = {}
    for number, line in enumerate(path.read_text().splitlines(), 1):
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        key, sep, value = line.partition("=")
        if not sep or key not in keys or key in conf or not VALUE.match(value):
            raise ValueError(f"{path.name}:{number}: bad line {line!r}")
        conf[key] = value
    missing = keys - set(conf)
    if missing:
        raise ValueError(f"{path.name}: missing {sorted(missing)}")
    for key, value in conf.items():
        if key.endswith("_sha256") and key not in ("hmi_known_addon_sha256", "wired_lib_known_sha256", "wired_runtime_known_sha256") and value and not SHA.match(value):
            raise ValueError(f"{path.name}: {key} is not a sha256")
        if key in SWITCHES and value not in SWITCHES[key]:
            raise ValueError(f"{path.name}: {key}={value} (allowed {SWITCHES[key]})")
    return conf


def pinned(conf, key, sha_key=None):
    sha_key = sha_key or key + "_sha256"
    path = ROOT / conf[key]
    data = path.read_bytes()
    if digest(data) != conf[sha_key]:
        raise ValueError(f"{conf[key]}: sha256 differs from {sha_key}.")
    return data


def si_image(data):
    """0.7.16: the wireless SI image must carry the iAP1 trigger hook.

    The patcher's trampoline for it is the only code in the SIHX cave (the last
    page of the file) that loads adapter slot +32. libsi_adapter.so holds the
    iAP1 launch flag back during wireless CarPlay, which is only safe with
    this hook, so an image without it is refused here."""
    cave = arm_elf(data, "smartphone_integrator", ())[-0x1000:]
    hook = bytes.fromhex("20c09ce5")  # ldr r12, [r12, #32]
    if len(data) % 0x1000 or cave[:4] != b"SIHX" or not any(
            cave[at:at + 4] == hook for at in range(0x100, 0x1000, 4)):
        raise ValueError("smartphone_integrator: not a wireless SI image with the iAP1 trigger hook.")
    return data


def region_config(name):
    conf = load_conf(REGIONS / f"{name}.conf", REGION_KEYS)
    if conf["region"] != name:
        raise ValueError(f"{name}.conf names region {conf['region']}.")
    if (conf["si_state18_release"] == "on") != (conf["si_layout"] == "mu0815"):
        # libsi_adapter.so releases state 18 by cave header (MU0815 only).
        raise ValueError("si_state18_release must be on exactly for the MU0815 SI layout.")
    markers = conf["markers"].split(",")
    unknown = set(markers) - set(MARKERS)
    if unknown or not REQUIRED_MARKERS <= set(markers) or len(set(markers)) != len(markers):
        raise ValueError(f"markers: unknown {sorted(unknown)} or missing {sorted(REQUIRED_MARKERS - set(markers))}")
    if ("pcm4ac-iap2-align" in markers) != (conf["iap2_align"] == "on"):
        raise ValueError("The pcm4ac-iap2-align marker must follow iap2_align.")
    if ("pcm4ac-alt-reconnect" in markers) != (conf["alt_screen_wireless"] == "on"):
        raise ValueError("The pcm4ac-alt-reconnect marker must follow alt_screen_wireless.")
    # 0.6.15: the boot audio hand-back is built into the HMI add-on (0.7.5: every profile's;
    # replace_hmi checks that the add-on jar and this switch agree).
    if ("pcm4ac-boot-audio-handback" in markers) != (conf["boot_audio_handback"] == "on"):
        raise ValueError("The pcm4ac-boot-audio-handback marker must follow boot_audio_handback.")
    if conf["spatial_audio"] == "on" and (conf["factory_libairplay_sha256"], conf["stock_dio_sha256"]) not in SPATIAL_VERIFIED:
        raise ValueError("spatial_audio=on needs a firmware listed in SPATIAL_VERIFIED.")
    return conf


def runtime_conf(conf, version):
    lines = ["# Written by package_region.py; read by runtime.sh, boot.sh and collect-evidence.sh."]
    lines += [f"version={version}"] + [f"{key}={conf[key]}" for key in RUNTIME_KEYS]
    return ("\n".join(lines) + "\n").encode()


def shared_version(shared):
    if not VERSION_RE.fullmatch(shared["version"]):
        raise ValueError(f"shared.conf: version={shared['version']} is not MAJOR.MINOR.PATCH[-rcN]")
    return shared["version"]


# 0.7.0: the base cards still carry the files of the A-number builds under
# their old names (cn-* markers and scripts, region-a21-shared). This build
# writes every one of them as pcm4ac-*; the old copies leave the card and its
# payload record, so an install holds only the new names.
LEGACY_NAME = re.compile(r"^(cn-[a-z0-9-]+(\.sh|\.awk|\.rules)?|region-a21-shared)$")


LEGACY_FEATURES = {"a20-touch-name-popup": "touch-name-popup", "a20r5-live-wifi-stop": "live-wifi-stop",
                   "a20r6-stale-gone-forget": "stale-gone-forget",
                   "a21-name-eap-dashboard-motion": "name-eap-dashboard-motion"}


def renamed(rel):
    """The 0.7.0 name of a base-card file (cn-firewall.sh -> pcm4ac-firewall.sh)."""
    if rel == "region-a21-shared":
        return "pcm4ac-build"
    stem, dot, ext = rel[3:].partition(".")
    return "pcm4ac-" + LEGACY_FEATURES.get(stem, stem) + dot + ext


def drop_legacy_names(files):
    """Remove the old-named files; return the new names of those the install
    carried (payload.sha256), which this build must install again."""
    gone = {name[len(PREFIX):] for name in files
            if name.startswith(PREFIX) and LEGACY_NAME.match(name[len(PREFIX):])}
    for rel in gone:
        del files[PREFIX + rel]
    manifest = PREFIX + "payload.sha256"
    rows = files[manifest][0].decode().splitlines()
    installed = {row.split("  ", 1)[1] for row in rows} & gone
    rows = [row for row in rows if row.split("  ", 1)[1] not in gone]
    files[manifest] = ("".join(row + "\n" for row in rows).encode(), files[manifest][1])
    return {renamed(rel) for rel in installed}


def put(files, name, data, mode):
    files[name] = (data, files[name][1] if name in files else mode)


# 0.8.5-rc4: the legacy restore card (package_region.py --region all
# --legacy-restore OUT). Cards from 0.8.5-rc3 on know no wired file from before
# 0.7.7 (floor_registry), so their Restore stock stops at an older install's
# wired files. This card is the universal card built with every known variant
# back (regions/legacy-restore-known.json: the add-on jars, wired libraries and
# renderers the 0.8.5-rc1 confs listed) and without the floor. Its GEM menu has
# Restore stock and the read-only/recovery items only; the install wrappers are
# not on the card.
LEGACY_RESTORE = False
LEGACY_KNOWN = REGIONS / "legacy-restore-known.json"
LEGACY_KEYS = {"hmi_addon": "hmi_known_addon_sha256", "wired_lib": "wired_lib_known_sha256",
               "wired_runtime": "wired_runtime_known_sha256"}
LEGACY_MAIN = ("pcm4-carplay-restore.sh",)
LEGACY_ADVANCED = ("pcm4-carplay-status.sh", "pcm4-wireless-status.sh", "pcm4-wireless-collect.sh",
                   "pcm4-wireless-firewall-restore.sh", "pcm4-wireless-sd-check.sh", "pcm4-reboot.sh")
LEGACY_README = """# PCM4 CarPlay legacy restore card (v{version})

For a unit installed with a card older than 0.7.7. Cards from 0.8.5-rc3 on do
not install over such a unit ("Unknown modified file" at the wired step) and
their Restore stock stops at its old wired files.

1. Put this card in SD1 and open GEM > PCM4_CarPlay.
2. Run "Restore stock". It puts back the stock wireless and wired files of any
   version from 0.6.x on. Restart the PCM when it says DONE.
3. Then install the current card as usual.

This card cannot install anything. Advanced has the status, log, firewall and
reboot items only.

# PCM4 CarPlay 旧版恢复卡（v{version}）

用于以 0.7.7 之前的卡安装过的车机。0.8.5-rc3 及之后的卡不会覆盖安装这类车机
（有线步骤提示 "Unknown modified file"），它们的 "Restore stock" 也会停在旧的
有线文件上。

1. 把本卡插入 SD1，打开 GEM > PCM4_CarPlay。
2. 运行 "Restore stock"。它会恢复 0.6.x 起任何版本的原厂无线和有线文件。
   显示 DONE 后重启 PCM。
3. 然后照常用当前版本的卡安装。

本卡不能安装任何内容。Advanced 里只有状态、日志、防火墙和重启项。
"""


def legacy_known(region, conf):
    """Add the pre-0.7.7 variants of this profile back to its known lists."""
    extra = json.loads(LEGACY_KNOWN.read_text())[region]
    for name, key in LEGACY_KEYS.items():
        have = [v for v in conf[key].split(",") if v]
        add = [v for v in extra[name] if v not in have]
        if any(not SHA.match(v) for v in add):
            raise ValueError(f"{LEGACY_KNOWN.name}: {region} {name}: not a sha256")
        conf[key] = ",".join(have + add)
    return conf


def legacy_menu(version):
    def item(script):
        label = {s: l for s, _, l in GEM_MAIN + GEM_ADVANCED + (REGION_CHECK,)}[script]
        return f'script\r\n    value sys 1 0x0100 "{SD}/esd/scripts/{script}"\r\n    label "{label}"\r\n\r\n'
    text = (f"# PCM4 CarPlay v{version} (legacy restore card), written by package_region.py.\r\n"
            f"screen {SCREEN} main\r\n\r\n"
            f'keyValue\r\n    value String sys 0x00000000 0\r\n    label "CarPlay v{version} - legacy restore card"\r\n'
            "    poll 0\r\n\r\n")
    text += "".join(item(script) for script in LEGACY_MAIN)
    text += f"screen {SCREEN}_Advanced {SCREEN}\r\n\r\n"
    text += "".join(item(script) for script in LEGACY_ADVANCED + (REGION_CHECK[0],))
    return text.encode()


def legacy_restore_card(card, version):
    """Restore-only GEM shell on a universal card built with LEGACY_RESTORE."""
    keep = set(LEGACY_MAIN + LEGACY_ADVANCED + (REGION_CHECK[0],))
    for name in [n for n in card if n.startswith(WRAPPERS)]:
        if name[len("esd/scripts/"):] not in keep:
            del card[name]
    card[MENU] = (legacy_menu(version), card[MENU][1])
    card["README.md"] = (LEGACY_README.replace("{version}", version).encode(), DATA)
    card.pop("README-INSTALL.md", None)
    for script in keep:
        if "esd/scripts/" + script not in card:
            raise ValueError(f"legacy restore card: no {script}")


def package(region, output):
    conf = region_config(region)
    if LEGACY_RESTORE:
        conf = legacy_known(region, conf)
    shared = load_conf(REGIONS / "shared.conf", SHARED_KEYS)
    version = shared_version(shared)
    base = ROOT / conf["base_card"]
    if digest(base.read_bytes()) != conf["base_card_sha256"]:
        raise ValueError(f"{base}: not the pinned region base card.")
    files = checked_card(base)
    rename_tree(files)
    carried = drop_legacy_names(files)

    patched_si = conf["factory_si_known_patched_sha256"]

    def factory_rows(si_sha):
        return {
            f"{conf['factory_btstack_sha256']}  eso/bin/apps/btstack",
            f"{si_sha}  eso/bin/apps/smartphone_integrator",
            f"{conf['factory_libairplay_sha256']}  eso/lib/libairplay.so",
            f"{conf['stock_dio_sha256']}  eso/bin/apps/dio_manager  {conf['wired_dio_sha256']}",
        }
    base_rows = set(files[PREFIX + "factory.sha256"][0].decode().splitlines())
    # 0.8.0: the MU1101 and MU1022 base cards were built from a car's FEC-patched
    # SI (then taken for the factory file); their SI row names the patched file.
    # The MU1302 base card (0.8.0) names the stock file.
    if base_rows != factory_rows(conf["factory_si_sha256"]) and not (
            patched_si and base_rows == factory_rows(patched_si)):
        raise ValueError(f"The base card is not a {region} card (factory.sha256).")
    # 0.7.4: a known non-stock factory SI (third-party binary FEC patch) is
    # accepted as the SI row's alternate; manage.sh warns when it matched. The
    # wireless SI stays region_si (built from the stock file).
    if patched_si:
        if patched_si == conf["factory_si_sha256"]:
            raise ValueError("factory_si_known_patched_sha256 equals the stock SI.")
        si_rows = (f"{conf['factory_si_sha256']}  eso/bin/apps/smartphone_integrator",
                   f"{patched_si}  eso/bin/apps/smartphone_integrator")
        rows = [f"{conf['factory_si_sha256']}  eso/bin/apps/smartphone_integrator  {patched_si}"
                if line in si_rows else line
                for line in files[PREFIX + "factory.sha256"][0].decode().splitlines()]
        old_entry = files[PREFIX + "factory.sha256"]
        files[PREFIX + "factory.sha256"] = (("\n".join(rows) + "\n").encode(),) + tuple(old_entry[1:])
    # 0.7.16: the base card still carries the first wireless SI image of its
    # region (base_si_sha256); the card gets region_si (below).
    for name, key in (("wireless/smartphone_integrator", "base_si_sha256"),
                      ("wireless/dio_manager", "stock_dio_sha256"),
                      ("airplay210.profile", "airplay_profile_sha256")):
        if digest(files[PREFIX + name][0]) != conf[key]:
            raise ValueError(f"The base card's {name} is not {key}.")

    # Shared and region-built binaries.
    binaries = {
        DAEMON: arm_elf(pinned(shared, "daemon"), "wireless-daemon", (
            b"CP_CAR_NAME_FILE", b"CP_EAP_SOCKET", b"CP_LOCATION_MOTION"),
            # 0.8.4: no Wi-Fi tuning in the daemon (window 32 gone; bundling is the
            # pcm4ac-start-ap.sh setting).
            absent=(b"addbapara", b"aggrpriotbl")),
        HOOK: arm_elf(pinned(shared, "hook"), "libcarplay_hook.so", (
            b"nvmedia AAC-LC ready", b"two-finger touch: dio_manager touch report layout matches",
            b"voice input: Opus limited to the stock voice rate")),
        PREFIX + "wireless/libsi_adapter.so": arm_elf(pinned(shared, "si_adapter"), "libsi_adapter.so", (
            b"[si-settle] device=", b"receiver exited before SI cleanup began; releasing state 18 now",
            b"si iap1: held=")),
        # 0.7.16: region-built SI image (gpl-source/patchers/si_wireless_patcher.py on the
        # stock file; MU1502 by derive_mu1502_si.py), with the iAP1 trigger hook.
        PREFIX + "wireless/smartphone_integrator": si_image(pinned(conf, "region_si")),
        PREFIX + "pcm4-vdata": arm_elf(pinned(shared, "vdata"), "pcm4-vdata", ()),
        PREFIX + "pcm4-iap2-vehicle": arm_elf(pinned(shared, "iap2_vehicle"), "pcm4-iap2-vehicle", ()),
        PREFIX + "pcm4-exlap-probe": arm_elf(pinned(shared, "exlap_probe"), "pcm4-exlap-probe", ()),
        PREFIX + "wireless/btstack": arm_elf(pinned(conf, "region_btstack"), "btstack", ()),
    }
    # 0.8.0: uaputl with the hotspot marker (gpl-source/patchers/uaputl_hotspot_patcher.py),
    # one per known stock build; manage.sh writes the one matching the unit's stock
    # file over it with the wireless dispatchers (stock kept in wired/, put back by
    # Restore stock).
    for build in UAPUTL_BUILDS:
        binaries[PREFIX + f"uaputl/{build}/uaputl"] = arm_elf(pinned(shared, f"uaputl_{build}"), "uaputl", (
            b"/ramdisk/var/run/pcm4-wireless/hotspot\0w\0", b"BSS started!", b"BSS stopped!"))
    # 0.8.5-rc6: the same for connectionmanager (20 MHz hotspot on MU0815/0816/0818).
    for build in CONNMAN_BUILDS:
        binaries[PREFIX + f"connectionmanager/{build}/connectionmanager"] = arm_elf(
            pinned(shared, f"connman_{build}"), "connectionmanager",
            (b" HTCapInfo=0x012c\n", b"Channel=%u\n#%s\nTxPowerLevel="))
    manage = (HERE / "manage.sh").read_bytes()
    for build in UAPUTL_BUILDS:
        if f":{shared[f'uaputl_{build}_sha256']}".encode() not in manage:
            raise ValueError(f"manage.sh does not know the patched uaputl {build}.")
    for build in CONNMAN_BUILDS:
        if f":{shared[f'connman_{build}_sha256']}".encode() not in manage:
            raise ValueError(f"manage.sh does not know the patched connectionmanager {build}.")
    if conf["iap2_align"] == "on":
        # Wired add-on (r5; 0.8.2): one build for every region; the driver profile
        # by size (the boot identity check has matched the files), every word it
        # touches checked; route guidance and 0x4E0E (USB phone address).
        binaries[PREFIX + "libpcm4-iap2-rgd.so"] = arm_elf(pinned(shared, "iap2_rgd"), "libpcm4-iap2-rgd.so", (
            b"ipod-drvr-iap2.so", b"mm-ipod.stock", b"RouteGuidanceDisplayComponent",
            b"DeviceTransportIdentifierNotification", b"/ramdisk/var/run/pcm4-wireless/usb-phone",
            b"usbid.rejected"))
        binaries[PREFIX + "pcm4-mm-ipod"] = arm_elf(pinned(shared, "mm_ipod_launcher"), "pcm4-mm-ipod", (
            b"--pcm4-check", b"/mnt/app/armle/usr/sbin/mm-ipod", b"libpcm4-iap2-rgd.so",
            b"usbid.rejected"))
    # 0.8.4-rc1: the wireless runtime's own mDNS responder (runtime.sh): stock mdnsd
    # patched by gpl-source/patchers/mdnsd_wireless_patcher.py (/var/run/mdnsw,
    # uap0 only). Replaces 0.8.2's wired mdns guard.
    binaries[PREFIX + "pcm4ac-mdnsd"] = arm_elf(pinned(shared, "mdnsd_wireless"), "pcm4ac-mdnsd", (
        b"/var/run/mdnsw/mdnsd\0", b"/var/run/mdnsw/mdnsd.pid\0", b"uap0\0"),
        absent=(b"/var/run/mdnsd/", b"MDNS_DIRECTLINK_IFACE"))
    # 0.8.4: the runtime (mDNS and bootstrap lifetime) and its mDNS probe,
    # built from gpl-source/hook/wireless/integration; every base card carries
    # the older builds (47f5d3d7, 951588d1), replaced here on every profile.
    binaries[PREFIX + "wireless_runtime"] = arm_elf(pinned(shared, "wireless_runtime"), "wireless_runtime", (
        b"runtime-child", b"mDNS not ready after", b"restoring mDNS, SI bootstrap retained"))
    binaries[PREFIX + "mdns_probe"] = arm_elf(pinned(shared, "mdns_probe"), "mdns_probe", (
        b"DNSServiceGetProperty", b"DNSSD_UDS_PATH"))
    alt = PREFIX + "libpcm4-carplay.so"
    if conf["alt_screen_wireless"] == "on":
        # One build for every region: it must carry the profile row of each.
        binaries[alt] = arm_elf(pinned(shared, "alt_screen_lib"), "libpcm4-carplay.so", (
            b"CN K0816 / MU0815", b"US K5186_1 / MU1476",
            conf["factory_libairplay_sha256"].encode()) + ZOOM_STRINGS)
    elif alt in files:
        raise ValueError("The base card already carries the wireless Alt Screen library.")
    for name, data in binaries.items():
        put(files, name, data, EXEC)

    # Shared scripts (legacy names kept on the card).
    scripts = dict(SCRIPTS)
    if conf["iap2_align"] == "on":
        scripts[ALIGN] = ALIGN
    # entry.sh, manage.sh and promotion-check.sh run from the card only; the
    # rest is installed and listed in payload.sha256 (recomputed below).
    for name, source in scripts.items():
        body = (HERE / source).read_bytes()
        if name.endswith(".sh"):
            shell_gate(source, body)
        put(files, PREFIX + name, body, DATA if name.endswith((".rules", ".conf", ".awk")) else EXEC)
    if conf["iap2_align"] == "off" and PREFIX + ALIGN in files:
        raise ValueError("The base card already carries the iAP2 overlay.")
    # The overlay is laid only over this exact stock script (same file on
    # CN K0816, P1502, ER and US); ours differs from it only in the table.
    if digest(files[PREFIX + "pcm4ac-start-ap.stock"][0]) != START_AP_STOCK_SHA256:
        raise ValueError("pcm4ac-start-ap.stock is not the stock start-ap.sh.")
    rules = files[PREFIX + "pcm4ac-firewall.rules"][0]
    if f"{conf['vdata_port']} }}".encode() not in rules or f"on {conf['hotspot_iface']} ".encode() not in rules:
        raise ValueError("pcm4ac-firewall.rules does not open vdata_port on hotspot_iface.")
    manifest, mode = files[PREFIX + "saved-pf.sha256"]
    lines = manifest.decode().splitlines()
    if sum(line.endswith("  saved-pf/pcm4-carplay-pf.conf") for line in lines) != 1:
        raise ValueError("saved-pf.sha256 does not list the saved CarPlay rules once.")
    # Every row from the card's own bytes: the rules and saved-profiles.sh
    # (upgrade actions, v0.6.1) are written by this script.
    lines = [f"{digest(files[PREFIX + line.split('  ', 1)[1]][0])}  {line.split('  ', 1)[1]}" for line in lines]
    files[PREFIX + "saved-pf.sha256"] = (("\n".join(lines) + "\n").encode(), mode)

    evidence = files[PREFIX + "collect-evidence.sh"][0]
    if (b"pidin ar" in evidence or re.search(rb"(cat|cp|od|tail|head|awk|sed|grep)[^\n|;]*vdata\.key", evidence)
            or re.search(rb"(cat|cp|od|tail|head|sed|grep)[^\n|;]*uaputl\.cfg", evidence)
            or b"sys_cfg_scan_channels" in evidence or b"wifi-driver.txt" not in evidence):
        raise ValueError("collect-evidence.sh would copy secrets or lost the Wi-Fi driver section.")

    # 0.8.5: CarPlay before navigation; lsd.sh uses these only while the setting is on.
    if not re.fullmatch(r"[1-9][0-9]{6,8}", conf["identity_lsd_jxe_size"]):
        raise ValueError(f"identity_lsd_jxe_size: {conf['identity_lsd_jxe_size']!r}")
    put(files, PREFIX + STARTUP_LIST, startup_order.move(pinned(conf, "hmi_startup_stock")), DATA)
    put(files, PREFIX + STARTUP_SIZE, f"{conf['identity_lsd_jxe_size']}\n".encode(), DATA)

    markers = conf["markers"].split(",")
    for name in markers:
        put(files, PREFIX + name, MARKERS[name], DATA)
    put(files, PREFIX + "region.conf", runtime_conf(conf, version), DATA)
    feature_text = (f"pcm4ac wireless CarPlay v{version}, {conf['label']} {conf['mu']} profile, built by "
                    f"package_region.py: state-18 release {conf['si_state18_release']}, iAP2 overlay "
                    f"{conf['iap2_align']}, wireless Alt Screen {conf['alt_screen_wireless']}, cluster map zoom "
                    f"and turn-by-turn, shared wired library.\n").encode()
    put(files, PREFIX + conf["feature"], feature_text, DATA)
    for name, (body, _) in sorted(files.items()):
        if name.startswith(PREFIX) and name.endswith(".sh") and not name.startswith(PREFIX + RESTORE_KIT + "pcm4ac-kit/"):
            shell_gate(name, body)
    update_payload_manifest(files, tuple(n[len(PREFIX):] for n in binaries) + (BOOTCARD,)
                            + ((ALIGN,) if conf["iap2_align"] == "on" else ())
                            + WIFI_AP_FILES + (STARTUP_LIST, STARTUP_SIZE)
                            + tuple(markers) + ("region.conf", conf["feature"]))
    if carried - {name[len(PREFIX):] for name in files}:
        raise ValueError(f"Renamed files missing from this build: {sorted(carried - {n[len(PREFIX):] for n in files})}")
    update_payload_manifest(files, tuple(sorted(carried)))

    # HMI add-on.
    registry, rmode = files[REGISTRY]
    for known in filter(None, conf["hmi_known_addon_sha256"].split(",")):
        if not SHA.match(known):
            raise ValueError(f"hmi_known_addon_sha256: {known!r}")
        line = f"/mnt/app/eso/hmi/lsd/jars/{ADDON}|{known}\n".encode()
        if line not in registry:
            registry += line
    files[REGISTRY] = (registry, rmode)
    # The base record's per-variant entries are the installed package's now.
    record = {key: value for key, value in json.loads(shell_text(files[RECORD][0].decode())).items()
              if not OLD_NAME.search(key.encode())}
    extra = set(filter(None, conf["hmi_extra_class"].split(",")))
    jar_path = ROOT / conf["hmi_addon_jar"]
    pinned(conf, "hmi_addon_jar", "hmi_addon_sha256")
    check_jar(jar_path)
    with ZipFile(BytesIO(jar_path.read_bytes())) as built:
        local = {name for name in built.namelist() if name.startswith("local/pcm4/")}
        helpers = helpers_for(files, jar_path, extra) | local
        if BT_LISTENER in built.namelist():
            helpers.add(BT_LISTENER)
    check_zoom_jar(jar_path)
    check_tbt_jar(jar_path)
    # 0.6.15: the boot audio hand-back also replaces LastmodeHandler (0.7.5: in every add-on).
    with ZipFile(BytesIO(jar_path.read_bytes())) as built:
        boot = {LASTMODE, BOOT_AUDIO} & set(built.namelist())
    if (conf["boot_audio_handback"] == "on") != (len(boot) == 2) or len(boot) == 1:
        raise ValueError(f"The wired add-on and boot_audio_handback disagree: {sorted(boot)}")
    # 0.6.16: the pairing window hooks the voice key (SDSHMIListener), every profile.
    hooked = {SERVICE_MANAGER, BTDSI, BUSY, COMBI, NP_TRACK, NP_FOCUS, SDS_LISTENER} | ({LASTMODE} if boot else set())
    # 0.7.14: the phone app's TelTerminalModeHandler (PatchTel), every profile from this jar on.
    with ZipFile(BytesIO(jar_path.read_bytes())) as built:
        if TEL_HANDLER in built.namelist():
            hooked.add(TEL_HANDLER)
        # 0.7.14: the media app's SourceController (PatchSrc, iPod hold during wireless CarPlay).
        if SOURCE_CONTROLLER in built.namelist():
            hooked.add(SOURCE_CONTROLLER)
        # 0.7.16: both cluster classes or neither (PatchNp).
        cluster = set(NP_CLUSTER) & set(built.namelist())
        if len(cluster) == 1:
            raise ValueError(f"The wired add-on has only one PatchNp class: {sorted(cluster)}")
        hooked |= cluster
        # 0.7.17: both skip classes or neither (PatchSkip).
        skip = set(CARPLAY_SKIP) & set(built.namelist())
        if len(skip) == 1:
            raise ValueError(f"The wired add-on has only one PatchSkip class: {sorted(skip)}")
        if skip:
            hooked.add(CARPLAY_SKIP[0])
        # 0.7.21: the skip tracker only with the skip classes (PatchSkipTrack).
        if SKIP_TRACK in built.namelist():
            if not skip:
                raise ValueError("The wired add-on has the PatchSkipTrack class without PatchSkip.")
            hooked.add(SKIP_TRACK)
        # 0.8.5: all three PatchNavi classes or none.
        navi = set(NAVI_GUARD) & set(built.namelist())
        if navi and len(navi) != len(NAVI_GUARD):
            raise ValueError(f"The wired add-on has only some PatchNavi classes: {sorted(navi)}")
        hooked |= navi
        # 0.7.19: both cluster source classes or neither (PatchActivating).
        source = set(CLUSTER_SOURCE) & set(built.namelist())
        if len(source) == 1:
            raise ValueError(f"The wired add-on has only one PatchActivating class: {sorted(source)}")
        if source:
            hooked.add(CLUSTER_SOURCE[0])
    jar_digest, manifest_digest = replace_callback(files, jar_path, hooked, helpers)
    record["addon_jar_sha256"] = jar_digest
    record["manifest_sha256"] = manifest_digest
    replace_wired_lib(files, conf, record)
    replace_wired_lsd(files, record)
    replace_wired_runtime(files, conf, record)
    if not LEGACY_RESTORE:
        floor_registry(files, conf)
    add_cluster_routes(files)
    files[RECORD] = ((json.dumps(record, indent=2) + "\n").encode(), files[RECORD][1])

    gem_shell(files, version, f"{conf['label']} {conf['train']} / {conf['mu']}")

    # Firmware identity of this profile: boot.sh checks it at every boot, the
    # universal card's pcm4-select/select.sh at every action.
    put(files, PREFIX + "identity.manifest", identity_manifest(files, conf), DATA)
    # After the HMI and wired library steps: the kit copies their manifests.
    kit = restore_kit(files)
    update_payload_manifest(files, ("identity.manifest", "identity-check.sh") + kit)
    gate_wireless_release({name: data for name, (data, _) in files.items()}, SD)
    gate_release_rule(files)

    rmode = files["README.md"][1]
    files["README-INSTALL.md"] = (CARD_INSTALL.replace("{version}", version).encode(), rmode)
    files["README.md"] = (CARD_README.format(version=version, label=conf["label"], train=conf["train"],
                                             mu=conf["mu"]).encode() + f"""
## {conf['label']} {conf['mu']}: what v{version} carries (package_region.py)

Built from shared parts and the {conf['region']} region config
(docs/REGION_PORTING.md).

- SI state-18 release (A17/A20r5): {conf['si_state18_release']}
- Two-finger touch from dio_manager (A20): {conf['touch_second_finger']}
- Wired iAP2 overlay, car data and car name (A18-A21): {conf['iap2_align']}
- Wireless Alt Screen (A15): {conf['alt_screen_wireless']}
- Cluster map zoom (A21 r3): on while CarPlay shows on the cluster map page,
  wired and wireless. Right roller press, map menu, untick Auto zoom,
  "Man. zoom", press, turn. Switch: CarPlay settings, "Map zoom".
- Cluster turn-by-turn (A21 r4, wired from r5): while the iPhone Maps route
  is active, its next maneuvers, distances, lanes and time to destination
  show on the cluster's navigation page; the PCM's own guidance is held back
  and comes back at route end or disconnect. Switch: CarPlay settings,
  "Turn guidance". Log: /tmp/pcm4-rgd.log (numbers only).
  Wired (r5): stock mm-ipod is started through /mnt/app/root/pcm4-wireless/
  pcm4-mm-ipod (a per-boot link, gone after a restart) with a preload that
  adds the route guidance component to the iPhone identification. Unknown
  firmware, the switch off or a rejected identification: stock mm-ipod.
  Logs: /ramdisk/var/run/pcm4-iap2/rgd.log, rgd.state, launcher.log.
- Wired Alt Screen library (A21 r4): the same shared libpcm4-carplay.so as
  wireless (offsets per libairplay sha256, unchanged from v0.4.2).
- Cluster nudge (r6): when the cluster stream stays idle after the iPhone
  accepted the cluster view (black Alt Screen until a reconnect, A21r2), the
  receiver asks the iPhone again: first the same view request, then stop and
  show. At most twice per session. Trace: cluster-nudge.
- Settings page (0.7.12): the Wireless start wait row is back. The 0.7.11
  add-on was built on the 0.7.8 page and lost it; a saved wait still applied.
- Boot screen (0.7.11): when the PCM was switched off on the CarPlay screen,
  it now starts on Home instead of showing "loading Home" until start-up
  finishes (35-50 s); CarPlay takes the screen when the iPhone connects.
  Log: /tmp/pcm4-boot-audio.log "S: saved screen=43 -> 40".
- Start wait (0.7.10): the start now follows the chosen wait; before, a
  Wi-Fi search for known phones running at start-up could hold it up to 15 s.
- Start wait (0.7.9): CarPlay settings page, Wireless start wait: the
  iPhone must be on the car Wi-Fi 15 s (default), 10 s, 5 s or 1 s before wireless
  CarPlay starts (/mnt/persist/pcm4-wireless/wifi-settle.conf). The stall
  watchdog no longer closes Bluetooth while the car is holding the start.
- GPS (0.7.8): location, speed and motion are offered on the Wi-Fi iAP2
  channel only; an iPhone that runs CarPlay 30 s without that channel is
  remembered and gets them on Bluetooth from its next connection (log
  "[location] ..."). Log: "[iap2] location start link=rfcomm|tunnel". The
  wireless hook logs what the iPhone asks for at setup ("phone SETUP:", no
  identifiers).
- Wireless AAC: {conf['aac']} (Cinemo if the firmware has it, else libnvmedia_audio.so)
- Car name: the PCM Bluetooth name as set; the factory name ("PORSCHE BT 1234")
  gets the model family ("PORSCHE BT 1234 - Macan"); fallback "Porsche PCM <id>"
  (+ family). Same rule as CN A21 r2.
""".encode(), rmode)
    gate_names(files)
    if output is not None:
        write_card(files, output)
    return files, conf


def restore_kit(files):
    """Copies of the card's restore files under pcm4-wireless/restore-kit/."""
    names = []
    for name in RESTORE_KIT_WIRELESS:
        names.append(RESTORE_KIT + name)
        put(files, PREFIX + names[-1], files[PREFIX + name][0], DATA if name.endswith(".sha256") else EXEC)
    for name in RESTORE_KIT_WIRED:
        source = f"pcm4ac-kit/{name}"
        names.append(f"{RESTORE_KIT}pcm4ac-kit/{name}")
        put(files, PREFIX + names[-1], files[source][0],
            DATA if name.endswith(("manifest",)) else EXEC)
    return tuple(names)


def check_zoom_jar(jar_path):
    """The A21 r3 add-on: hooked CombiBAPListener, ClusterZoom, the bridge accessor, the switch."""
    with ZipFile(BytesIO(jar_path.read_bytes())) as built:
        names = set(built.namelist())
        if not {COMBI, ZOOM_HELPER, BRIDGE} <= names:
            raise ValueError(f"{jar_path}: the cluster map zoom classes are missing.")
        combi, helper, bridge = built.read(COMBI), built.read(ZOOM_HELPER), built.read(BRIDGE)
        if combi[7] != 48 or b"local/pcm4/ClusterZoom" not in combi or helper[7] != 48:
            raise ValueError(f"{jar_path}: CombiBAPListener is not hooked for cluster map zoom.")
        for marker in (b"/tmp/pcm4-cluster-zoom", b"/tmp/pcm4-cluster-zoom.log", b"/tmp/pcm4-flags-state", b"PCM4ZOOM1"):
            if marker not in helper:
                raise ValueError(f"{jar_path}: ClusterZoom lacks {marker.decode()!r}.")
        if b"pcm4ClusterOwned" not in bridge or b"pcm4ClusterOwned" not in helper:
            raise ValueError(f"{jar_path}: ProjectionBridge lacks pcm4ClusterOwned().")
        page = b"".join(built.read(n) for n in names if n.startswith("local/pcm4/Pcm4acPage"))
        if b"Map zoom" not in page:  # 0.6.7 short label
            raise ValueError(f"{jar_path}: Pcm4acPage lacks the Cluster map zoom switch.")


TBT_CLASSES = tuple(f"local/pcm4/{n}.class" for n in (
    "ClusterTbt", "ClusterTbt$Reader", "ClusterTbt$StockUnits", "TbtGate", "TbtRoute", "TbtMapper", "TbtOutput"))


def check_tbt_jar(jar_path):
    """The A21 r4 add-on: setCombiService wraps the BAP service in ClusterTbt, the reader, the switch."""
    with ZipFile(BytesIO(jar_path.read_bytes())) as built:
        names = set(built.namelist())
        if not set(TBT_CLASSES) <= names:
            raise ValueError(f"{jar_path}: the cluster turn-by-turn classes are missing.")
        combi = built.read(COMBI)
        if b"local/pcm4/ClusterTbt" not in combi or any(built.read(n)[7] != 48 for n in TBT_CLASSES):
            raise ValueError(f"{jar_path}: CombiBAPListener is not hooked for cluster turn-by-turn.")
        tbt = b"".join(built.read(n) for n in TBT_CLASSES)
        for marker in (b"/tmp/pcm4-rgd.log", b"/tmp/pcm4-flags-state", b"127.0.0.1", b"PCM4RGDLOG1", b"@routeguidance"):
            if marker not in tbt:
                raise ValueError(f"{jar_path}: ClusterTbt lacks {marker.decode()!r}.")
        page = b"".join(built.read(n) for n in names if n.startswith("local/pcm4/Pcm4acPage"))
        if b"Turn guidance" not in page:  # 0.6.7 short label
            raise ValueError(f"{jar_path}: Pcm4acPage lacks the Turn-by-turn in cluster switch.")


def replace_wired_lib(files, conf, record):
    """A21 r4: the wired Alt Screen library (the wired package) is
    the shared libpcm4-carplay.so, the same binary as alt_screen_lib. The
    v0.4.2 library and the r3 wired builds (wired_lib_known_sha256) stay known
    variants, so an installed one is a known upgrade."""
    alt = files.get(PREFIX + "libpcm4-carplay.so")
    if alt is None or conf["wired_lib_sha256"] != digest(alt[0]):
        raise ValueError("wired_lib must be the shared alt_screen_lib (A21 r4).")
    new = arm_elf(pinned(conf, "wired_lib"), "wired libpcm4-carplay.so",
                  (conf["factory_libairplay_sha256"].encode(), b"CARPLAY_DIO_OWNER_MODE",
                   b"CN K0816 / MU0815", b"US K5186_1 / MU1476") + ZOOM_STRINGS)
    old_digest, new_digest = conf["wired_lib_base_sha256"], digest(new)
    path = FULL
    old, mode = files[path + WIRED_LIB]
    if digest(old) != old_digest:
        raise ValueError("The wired library is not wired_lib_base_sha256.")
    files[path + WIRED_LIB] = (new, mode)
    manifest, mmode = files[path + "manifest"]
    row = f"{WIRED_LIB}|{WIRED_LIB_PATH}|755|{old_digest}|NEW".encode()
    if manifest.decode().splitlines().count(row.decode()) != 1:
        raise ValueError("The wired manifest lacks the wired library row.")
    files[path + "manifest"] = (manifest.replace(row, row.replace(old_digest.encode(), new_digest.encode())), mmode)
    sums, smode = files[path + "SHA256SUMS"]
    line = f"{old_digest}  {WIRED_LIB}".encode()
    if sums.count(line) != 1 or sums.count(old_digest.encode()) != 1:
        raise ValueError("The wired SHA256SUMS lacks the wired library once.")
    files[path + "SHA256SUMS"] = (sums.replace(line, f"{new_digest}  {WIRED_LIB}".encode()), smode)
    record["manifest_sha256"] = digest(files[path + "manifest"][0])
    registry, rmode = files[REGISTRY]
    lines = registry.decode().splitlines()
    if f"{WIRED_LIB_PATH}|{old_digest}" not in lines:
        raise ValueError("The wired installer does not know the v0.4.2 wired library.")
    known = [k for k in conf["wired_lib_known_sha256"].split(",") if k]
    for value in known:
        if not SHA.match(value):
            raise ValueError(f"wired_lib_known_sha256: {value!r}")
    for value in known + [new_digest]:
        if f"{WIRED_LIB_PATH}|{value}" not in lines:
            registry += f"{WIRED_LIB_PATH}|{value}\n".encode()
            lines.append(f"{WIRED_LIB_PATH}|{value}")
    files[REGISTRY] = (registry, rmode)
    if record.get("native_hook_sha256") == old_digest:
        record["native_hook_sha256"] = new_digest


WIRED_RUNTIME = "pcm4-projection-runtime"


def replace_wired_runtime(files, conf, record):
    """0.6.9 cluster profile: the region's wired v0.4.3 renderer (its v0.4.2
    source plus native/pcm4_cluster_display.h: standard unchanged, cayenne
    240x256 at 0,0). The v0.4.2 renderer stays a known variant."""
    new = arm_elf(pinned(conf, "wired_runtime"), "pcm4-projection-runtime",
                  (b"/tmp/pcm4-cluster-profile", b"runtime-cluster-profile-changed"))
    old_digest, new_digest = conf["wired_runtime_base_sha256"], digest(new)
    target = None
    path = FULL
    old, mode = files[path + WIRED_RUNTIME]
    if digest(old) != old_digest:
        raise ValueError("The wired renderer is not wired_runtime_base_sha256.")
    files[path + WIRED_RUNTIME] = (new, mode)
    manifest, mmode = files[path + "manifest"]
    rows = manifest.decode().splitlines()
    hits = [i for i, row in enumerate(rows) if row.startswith(f"{WIRED_RUNTIME}|") and f"|{old_digest}|" in row]
    if len(hits) != 1:
        raise ValueError("The wired manifest lacks the wired renderer row.")
    target = rows[hits[0]].split("|")[1]
    rows[hits[0]] = rows[hits[0]].replace(f"|{old_digest}|", f"|{new_digest}|")
    files[path + "manifest"] = (("\n".join(rows) + "\n").encode(), mmode)
    sums, smode = files[path + "SHA256SUMS"]
    line = f"{old_digest}  {WIRED_RUNTIME}".encode()
    if sums.count(line) != 1 or sums.count(old_digest.encode()) != 1:
        raise ValueError("The wired SHA256SUMS lacks the wired renderer once.")
    files[path + "SHA256SUMS"] = (sums.replace(line, f"{new_digest}  {WIRED_RUNTIME}".encode()), smode)
    record["manifest_sha256"] = digest(files[path + "manifest"][0])
    registry, rmode = files[REGISTRY]
    lines = registry.decode().splitlines()
    if f"{target}|{old_digest}" not in lines:
        raise ValueError("The wired installer does not know the v0.4.2 wired renderer.")
    known = [k for k in conf["wired_runtime_known_sha256"].split(",") if k]
    for value in known:
        if not SHA.match(value):
            raise ValueError(f"wired_runtime_known_sha256: {value!r}")
    for value in known + [new_digest]:
        if f"{target}|{value}" not in lines:
            registry += f"{target}|{value}\n".encode()
            lines.append(f"{target}|{value}")
    files[REGISTRY] = (registry, rmode)


# 0.6.9: the wired card's cluster profile routes (wired v0.4.3+ action.sh).
CLUSTER_ROUTES = b"""  wired-cluster-profile-status)
    echo 'Cluster profile (CAR > CarPlay settings > Cluster display, or GEM).'
    echo 'Saved profile, as published by the PCM settings service:'
    if [ -f "$prefix/tmp/pcm4-cluster-profile" ];then cat "$prefix/tmp/pcm4-cluster-profile";else echo 'Not published yet: Standard 448 (default) is used';fi
    echo 'Last advertised profile (diagnostic record):'
    if [ -f "$prefix/tmp/pcm4-cluster-profile-active" ];then cat "$prefix/tmp/pcm4-cluster-profile-active";else echo 'No CarPlay connection since PCM start';fi
    echo 'Standard 448: the full 448 x 448 cluster map, for every car except the one below.'
    echo 'Cayenne 958 (240x256): only for a Cayenne 958.2 retrofit whose cluster shows'
    echo 'the stock map in its top-left 240 x 257 corner. Experimental; not vehicle-tested.'
    echo 'A change applies at the next CarPlay connection.' ;;
  wired-cluster-profile-standard|wired-cluster-profile-cayenne)
    verify_current;request setting "${1#wired-}"
    echo 'Saved through database service. Disconnect and reconnect CarPlay, or restart PCM, to apply.' ;;
"""
CLUSTER_ANCHOR = b"  wired-db-status) verify_current;request status '' ;;\n"


def add_cluster_routes(files):
    name = "pcm4ac-kit/wired/action.sh"
    body, mode = files[name]
    if b"wired-cluster-profile-" in body or body.count(CLUSTER_ANCHOR) != 1:
        raise ValueError("The wired action.sh is not the v0.4.2 one (cluster routes).")
    files[name] = (body.replace(CLUSTER_ANCHOR, CLUSTER_ROUTES + CLUSTER_ANCHOR), mode)


WIRED_LSD = "lsd.sh"
WIRED_LSD_PATH = "/mnt/app/eso/hmi/lsd/lsd.sh"
# The v0.4.2 wired lsd.sh (stock plus the pcm4-projection VMOPTIONS lines).
WIRED_LSD_BASE = "13c236064a97410156fa0b2a90e4afcd66f08c72a9914f57b56799f26ca87261"
WATCHER_DIR = "/mnt/app/root/pcm4-bootcard"
LSD_WATCHER = f"""
# PCM4 (v0.6.7): the boot-time SD card check of wired CarPlay / Alt Screen
# (pcm4-log.txt, pcm4-restore.txt), installed by carplay.sh. Once per boot:
# the RAM gate is shared with the wireless boot.sh, so only one copy runs.
# Detached, low priority, after the HMI is started; nothing here waits for it.
if [ -f {WATCHER_DIR}/pcm4-bootcard.sh ] && [ -d /ramdisk/var/run ] && mkdir /ramdisk/var/run/pcm4-bootcard 2>/dev/null; then
	if command -v nice >/dev/null 2>&1; then
		( nice -n 10 sh {WATCHER_DIR}/pcm4-bootcard.sh </dev/null >/dev/null 2>&1 & ) 2>/dev/null
	else
		( sh {WATCHER_DIR}/pcm4-bootcard.sh </dev/null >/dev/null 2>&1 & ) 2>/dev/null
	fi
fi
""".encode()
# The 0.6.7-0.7.17 lsd.sh (v0.4.2 + LSD_WATCHER): installed on cars now, so a known variant.
WIRED_LSD_0617 = "a6609df058807e06f213060e6650fc81875f342ae651709cd730f9ea56b0a94f"
# 0.7.18-0.8.5: Navigation start wait (settings page -> keeper -> nav-wait.conf). The stock
# HMI start-up waits up to WAIT_FOR_MAP_AVAILABLE ms for navigation; the stock lsd.sh sets it
# to 20000 once, and 0.7.18-0.8.5 replaced that line with LSD_NAV_WAIT. Removed in 0.8.6 (no
# gain in the car): the stock line stays. LSD_NAV_WAIT is kept only to recognise the
# 0.7.18-0.8.5 lsd.sh installed on cars.
STOCK_NAV_WAIT = b'VMOPTIONS="$VMOPTIONS -DWAIT_FOR_MAP_AVAILABLE=20000"\n'
LSD_NAV_WAIT = b"""# PCM4 (0.7.18): Navigation start wait from the CarPlay settings page (stock 20000 ms).
# No file, an unreadable file or any other value: stock. Built-ins only.
PCM4_NAV_WAIT=20000
if [ -f /mnt/persist/pcm4-wireless/nav-wait.conf ] && [ -r /mnt/persist/pcm4-wireless/nav-wait.conf ]; then
	PCM4_NAV_CONF=
	{ read PCM4_NAV_CONF; } 2>/dev/null < /mnt/persist/pcm4-wireless/nav-wait.conf
	case "$PCM4_NAV_CONF" in
	ms=3000|ms=5000|ms=10000) PCM4_NAV_WAIT=${PCM4_NAV_CONF#ms=} ;;
	esac
fi
VMOPTIONS="$VMOPTIONS -DWAIT_FOR_MAP_AVAILABLE=$PCM4_NAV_WAIT"
"""
# The 0.7.18-0.8.4 lsd.sh (STOCK_NAV_WAIT replaced + LSD_WATCHER): installed on cars now, a known variant.
WIRED_LSD_0718 = "ebb6fb5aac937f14923787dd55b2309bb6669e15c50bb6e6e6c44cb820d26822"
# The 0.8.5 lsd.sh (0.7.18 + LSD_HMI_STARTUP): installed on cars now, a known variant.
WIRED_LSD_085 = "28bf0e44c54cd5b1d4bf75ab79a8a4a767827b6f8f8e46c184cb269e28c3e2e6"
# 0.8.5: CarPlay before navigation (settings page -> keeper -> startup-before-navi.enabled).
# The stock HMI reads hmi_startup.json from this folder when one is there (a stock unit has
# none), else the copy inside lsd.jxe. With the setting on, the folder is the wireless
# package's startup/, whose hmi_startup.json is this profile's stock list with TerminalMode
# moved to right after Search (startup_order.py). Only when lsd.jxe is the stock one and
# has the size that list was made for; a developer-mode unit or a unit with its own list
# in lsd/ stays stock. A missing or broken file makes the HMI use the stock list.
STOCK_HMI_STARTUP = b'VMOPTIONS="$VMOPTIONS -Dipl.config.dir.hmi_startup=$BASE_DIR/lsd"\n'
STARTUP_DIR = "/mnt/app/root/pcm4-wireless/startup"
LSD_HMI_STARTUP = f"""# PCM4 (0.8.5): CarPlay before navigation from the CarPlay settings page (stock: off).
# Anything unexpected: the stock folder. /tmp/pcm4-startup-order says which was used.
PCM4_STARTUP_DIR=$BASE_DIR/lsd
PCM4_STARTUP_WHY=off
if [ -f /mnt/persist/pcm4-wireless/startup-before-navi.enabled ]; then
	PCM4_STARTUP_WHY=unchecked
	if [ -f {STARTUP_DIR}/hmi_startup.json ] && [ -r {STARTUP_DIR}/hmi_startup.json ] &&
		[ -r {STARTUP_DIR}/lsd.jxe.size ] && [ ! -f "$DEV_ACTIVATED" ] &&
		[ ! -e $BASE_DIR/lsd/hmi_startup.json ] && [ -f $LSD_DIR/lsd.jxe ]; then
		PCM4_STARTUP_SIZE=
		{{ read PCM4_STARTUP_SIZE; }} 2>/dev/null < {STARTUP_DIR}/lsd.jxe.size
		PCM4_STARTUP_NOW=$(ls -lL $LSD_DIR/lsd.jxe 2>/dev/null | awk 'NR == 1 && $5 ~ /^[0-9]+$/ {{ print $5 }}' 2>/dev/null)
		PCM4_STARTUP_WHY="lsd.jxe size $PCM4_STARTUP_NOW, list for $PCM4_STARTUP_SIZE"
		if [ -n "$PCM4_STARTUP_SIZE" ] && [ "$PCM4_STARTUP_NOW" = "$PCM4_STARTUP_SIZE" ]; then
			PCM4_STARTUP_DIR={STARTUP_DIR}
			PCM4_STARTUP_WHY="before navigation"
		fi
	fi
fi
echo "$PCM4_STARTUP_WHY" > /tmp/pcm4-startup-order 2>/dev/null
VMOPTIONS="$VMOPTIONS -Dipl.config.dir.hmi_startup=$PCM4_STARTUP_DIR"
""".encode()


def replace_wired_lsd(files, record):
    """v0.6.7: the wired lsd.sh (the wired package) also starts
    the installed boot-time SD card check, after the j9 start. 0.8.5: it points
    the HMI at the reordered start-up list when CarPlay before navigation is on.
    0.8.6: the stock navigation wait line is no longer replaced (0.7.18-0.8.5
    did). The v0.4.2, 0.6.7-0.7.17, 0.7.18-0.8.4 and 0.8.5 wired lsd.sh stay known
    variants, so an installed one is an upgrade."""
    new = None
    path = FULL
    old, mode = files[path + WIRED_LSD]
    if digest(old) != WIRED_LSD_BASE:
        raise ValueError("The wired lsd.sh is not the v0.4.2 one.")
    if not old.endswith(b"\nfi\n") or b"pcm4-bootcard" in old:
        raise ValueError("The wired lsd.sh does not end with the j9 start.")
    if digest(old + LSD_WATCHER) != WIRED_LSD_0617:
        raise ValueError("The v0.4.2 lsd.sh with the watcher is not the 0.6.7-0.7.17 one.")
    if old.count(STOCK_NAV_WAIT) != 1 or old.count(b"WAIT_FOR_MAP_AVAILABLE") != 1:
        raise ValueError("The wired lsd.sh does not set the stock navigation wait once.")
    if digest(old.replace(STOCK_NAV_WAIT, LSD_NAV_WAIT) + LSD_WATCHER) != WIRED_LSD_0718:
        raise ValueError("The v0.4.2 lsd.sh with the navigation wait is not the 0.7.18-0.8.4 one.")
    if digest(old.replace(STOCK_NAV_WAIT, LSD_NAV_WAIT).replace(STOCK_HMI_STARTUP, LSD_HMI_STARTUP) + LSD_WATCHER) != WIRED_LSD_085:
        raise ValueError("The v0.4.2 lsd.sh with the navigation wait and start-up list is not the 0.8.5 one.")
    if old.count(STOCK_HMI_STARTUP) != 1 or old.count(b"-Dipl.config.dir.hmi_startup=") != 1:
        raise ValueError("The wired lsd.sh does not set the stock start-up list folder once.")
    if old.index(b"DEV_ACTIVATED=") > old.index(STOCK_HMI_STARTUP) or old.index(b"export LSD_DIR=") > old.index(STOCK_HMI_STARTUP):
        raise ValueError("The wired lsd.sh sets DEV_ACTIVATED or LSD_DIR after the start-up list folder.")
    new = old.replace(STOCK_HMI_STARTUP, LSD_HMI_STARTUP) + LSD_WATCHER
    if new.count(STOCK_NAV_WAIT) != 1 or new.count(b"-DWAIT_FOR_MAP_AVAILABLE=") != 1 or b"nav-wait.conf" in new:
        raise ValueError("The navigation wait is not the stock line, once.")
    if new.count(b"-Dipl.config.dir.hmi_startup=") != 1:
        raise ValueError("The start-up list folder is not set once.")
    new_digest = digest(new)
    files[path + WIRED_LSD] = (new, mode)
    manifest, mmode = files[path + "manifest"]
    rows = manifest.decode().splitlines()
    hits = [i for i, row in enumerate(rows) if row.startswith(f"{WIRED_LSD}|{WIRED_LSD_PATH}|755|{WIRED_LSD_BASE}|")]
    if len(hits) != 1:
        raise ValueError("The wired manifest lacks the wired lsd.sh row.")
    rows[hits[0]] = rows[hits[0]].replace(f"|{WIRED_LSD_BASE}|", f"|{new_digest}|")
    files[path + "manifest"] = (("\n".join(rows) + "\n").encode(), mmode)
    sums, smode = files[path + "SHA256SUMS"]
    line = f"{WIRED_LSD_BASE}  {WIRED_LSD}".encode()
    if sums.count(line) != 1 or sums.count(WIRED_LSD_BASE.encode()) != 1:
        raise ValueError("The wired SHA256SUMS lacks the wired lsd.sh once.")
    files[path + "SHA256SUMS"] = (sums.replace(line, f"{new_digest}  {WIRED_LSD}".encode()), smode)
    record["manifest_sha256"] = digest(files[path + "manifest"][0])
    registry, rmode = files[REGISTRY]
    lines = registry.decode().splitlines()
    if f"{WIRED_LSD_PATH}|{WIRED_LSD_BASE}" not in lines:
        raise ValueError("The wired installer does not know the v0.4.2 wired lsd.sh.")
    for known in (WIRED_LSD_0617, WIRED_LSD_0718, WIRED_LSD_085, new_digest):
        if f"{WIRED_LSD_PATH}|{known}" not in lines:
            registry += f"{WIRED_LSD_PATH}|{known}\n".encode()
    files[REGISTRY] = (registry, rmode)


# 0.8.5-rc3: no upgrade from a build before 0.7.7. From 0.7.7 on every wired
# file but the add-on jar and lsd.sh is this card's own (same base card,
# library and renderer on every profile), so the wired installer knows only:
# this card's files and their stock originals (wired/full/manifest), the add-on
# jars in hmi_known_addon_sha256 (0.7.7 on), the 0.7.7-0.7.17, 0.7.18-0.8.4 and 0.8.5
# lsd.sh, and any wired_lib/runtime_known_sha256 entry. An older install stops
# at the wired step ("Unknown modified file") with nothing changed; its own
# card or the restore card restores it.
def floor_registry(files, conf):
    allowed = set()
    for line in files[FULL + "manifest"][0].decode().splitlines():
        fields = line.split("|")
        if len(fields) != 5:
            raise ValueError(f"wired/full/manifest: bad row {line!r}")
        for value in fields[3:]:
            if SHA.match(value):
                allowed.add((fields[1], value))
    jar = f"/mnt/app/eso/hmi/lsd/jars/{ADDON}"
    for key, path in (("hmi_known_addon_sha256", jar), ("wired_lib_known_sha256", WIRED_LIB_PATH),
                      ("wired_runtime_known_sha256", "/mnt/app/root/pcm4-projection/pcm4-projection-runtime")):
        allowed |= {(path, value) for value in conf[key].split(",") if value}
    # 0.8.6: the 0.8.5 lsd.sh is now an older install too (Navigation start wait removed).
    allowed |= {(WIRED_LSD_PATH, WIRED_LSD_0617), (WIRED_LSD_PATH, WIRED_LSD_0718), (WIRED_LSD_PATH, WIRED_LSD_085)}
    registry, rmode = files[REGISTRY]
    kept, dropped = [], 0
    for line in registry.decode().splitlines():
        path, _, value = line.partition("|")
        if line and SHA.match(value) and (path, value) not in allowed:
            dropped += 1
            continue
        kept.append(line)
    have = {tuple(line.partition("|")[::2]) for line in kept}
    missing = sorted(allowed - have)
    if missing:
        raise ValueError(f"known-variants.manifest lacks {missing[:3]}")
    files[REGISTRY] = (("\n".join(kept) + "\n").encode(), rmode)
    print(f"known-variants.manifest: {len(have)} rows kept (0.7.7 on), {dropped} older rows dropped")


# Unit files the stack depends on, with the conf key of their stock sha256.
# Every one is "need": it must exist and match. See docs/REGION_PORTING.md.
# r6b: /etc/mm/iap2.cfg is not a row. It is a config on writable flash that
# can differ per car on the same firmware (the CN test car's does), it never
# told CN from US, and pcm4ac-iap2-align.sh only ever overlays it in RAM from
# whatever stock copy the car has ([accessory] required, rejection falls back
# to stock). iap2_cfg_stock_sha256 stays the build-time test reference.
IDENTITY_FIXED = (
    ("need", "/mnt/app/eso/lib/libairplay.so", "factory_libairplay_sha256"),
    ("need", "/mnt/app/armle/lib/libnvss_video.so", "identity_nvss_video_sha256"),
    ("need", "/mnt/app/root/lib-target/libnvmedia_audio.so", "identity_nvmedia_audio_sha256"),
    ("need", "/eso/lib/libutil.so", "identity_libutil_sha256"),
    # r6d: "ipod" follows the r5 per-boot launcher link to the RAM stock copy.
    ("ipod", "/mnt/app/armle/usr/sbin/mm-ipod", "identity_mm_ipod_sha256"),
    ("need", "/mnt/app/armle/lib/dll/ipod-drvr-iap2.so", "iap2_driver_sha256"),
    ("need", "/mnt/app/armle/usr/lib/libiap2client.so.1", "identity_iap2client_sha256"),
    ("hmi", "/ifs/lsd.jxe", "identity_lsd_jxe_sha256"),
)
PF_PROFILES = ("pf.conf", "pf.ecm0.conf", "pf.mlan0.conf", "pf.ppp0.conf")


def identity_manifest(files, conf):
    """identity.manifest rows: KIND PATH SHA256[,SHA256...] (identity-check.sh)."""
    def sha_of(name):
        return digest(files[PREFIX + name][0])

    rows = [(kind, path, [conf[key]]) for kind, path, key in IDENTITY_FIXED]
    if conf["iap2_cfg"] != "/etc/mm/iap2.cfg":
        raise ValueError("iap2_cfg: identity.manifest expects /etc/mm/iap2.cfg.")
    # Services replaced by the installed dispatchers; the factory copies they
    # keep in pcm4-wireless/wired/ must be the factory ones.
    rows.append(("need", "/mnt/app/eso/bin/apps/btstack", [conf["factory_btstack_sha256"], sha_of("dispatch/btstack")]))
    factory_si = [conf["factory_si_sha256"]] + ([conf["factory_si_known_patched_sha256"]]
                                                 if conf["factory_si_known_patched_sha256"] else [])
    rows.append(("need", "/mnt/app/eso/bin/apps/smartphone_integrator",
                 factory_si + [sha_of("dispatch/smartphone_integrator")]))
    rows.append(("opt", "/mnt/app/root/pcm4-wireless/wired/btstack", [conf["factory_btstack_sha256"]]))
    rows.append(("opt", "/mnt/app/root/pcm4-wireless/wired/smartphone_integrator", factory_si))
    # PF profiles: factory, or the saved-firewall profiles of this card.
    for name in PF_PROFILES:
        rows.append(("need", f"/mnt/system/etc/{name}",
                     [sha_of(f"saved-pf/stock/{name}"), sha_of(f"saved-pf/modified/{name}")]))
    # Wired files: stock (where the firmware has one) plus every variant the
    # wired installer knows and this card's own builds.
    variants = {}
    for line in files[REGISTRY][0].decode().splitlines():
        path, _, value = line.partition("|")
        if line and SHA.match(value):
            variants.setdefault(path, []).append(value)
    for line in files[FULL + "manifest"][0].decode().splitlines():
        fields = line.split("|")
        if len(fields) != 5:
            raise ValueError(f"wired/full/manifest: bad row {line!r}")
        _, path, _, new, old = fields
        for value in (new, old):
            if SHA.match(value):
                variants.setdefault(path, []).append(value)
    if conf["stock_dio_sha256"] not in variants.get("/mnt/app/eso/bin/apps/dio_manager", ()) or \
            conf["wired_dio_sha256"] not in variants["/mnt/app/eso/bin/apps/dio_manager"]:
        raise ValueError("The wired installer does not know the stock and wired dio_manager.")
    for path in sorted(variants):
        if not path.startswith("/mnt/app/") or ".." in path:
            raise ValueError(f"known variant path {path!r}")
        kind = "need" if path in ("/mnt/app/eso/bin/apps/dio_manager", "/mnt/app/eso/hmi/lsd/lsd.sh") else "opt"
        if kind == "opt" and not path.startswith(("/mnt/app/root/pcm4-projection/", "/mnt/app/eso/hmi/lsd/jars/")):
            raise ValueError(f"unexpected wired path {path!r}")
        rows.append((kind, path, variants[path]))
    seen = set()
    lines = ["# Firmware identity of this profile (package_region.py). A unit matches only",
             "# if every row holds; see identity-check.sh and docs/REGION_PORTING.md."]
    for kind, path, values in rows:
        values = sorted(set(values))
        if path in seen or not values or not all(SHA.match(v) for v in values):
            raise ValueError(f"identity row {path!r}")
        seen.add(path)
        lines.append(f"{kind} {path} {','.join(values)}")
    return ("\n".join(lines) + "\n").encode()


# P1502 (CN, MU1502) runs the US stack; its identity rows (factory btstack and
# SI, stock dio_manager, libutil, lsd.jxe) tell it from MU1476. ER (MU1394)
# differs from all three in libairplay, NvSS, NvMedia, SI, btstack, dio_manager,
# libutil, lsd.jxe and the PF profiles.
# 0.7.5: mu0816 is the MU0815 code relinked and mu1101 the MU1394 code
# relinked; each differs from its parent in factory btstack and SI, stock
# dio_manager, libutil and lsd.jxe, so no two profiles can both hold.
# 0.7.5: profile ids are the MU only (until 0.7.4: cn-k0816-mu0815, us-mu1476,
# cn-p1502-mu1502, er-k5126-mu1394). The id names the conf, the card and the
# universal card's profile folder and is written to the install record; no
# script compares it, so a unit installed under an old id upgrades as before.
# 0.7.14: mu0818 is the MU0815 code rebuilt; it differs from MU0815 in factory
# btstack and SI, stock dio_manager, lsd.jxe and NvSS, and from MU0816 also in
# libutil.
# 0.7.20: mu1022 is the MU1101 code relinked; it differs from MU1101 in
# factory btstack and SI, stock dio_manager, libutil and lsd.jxe.
# 0.8.0: mu1302 is the MU1101 code relinked as well; it differs from MU1101
# and MU1022 in factory btstack and SI, stock dio_manager, libutil, lsd.jxe
# and iap2.cfg.
UNIVERSAL = ("mu0815", "mu1476", "mu1502", "mu1394", "mu0816", "mu1101", "mu0818", "mu1022", "mu1302")
SELECT = "pcm4-select/"
SELECT_SCRIPTS = {"select.sh": "region-select.sh", "identity-check.sh": "identity-check.sh"}


def universal_wrapper(name, body):
    """Route a region GEM wrapper through pcm4-select/select.sh."""
    lines = body.decode().splitlines()
    last = lines[-1]
    wired = re.fullmatch(r'/bin/sh /net/mmx/fs/sda0/pcm4ac-kit/wired/entry\.sh (wired-[a-z0-9-]+)', last)
    wireless = re.fullmatch(r'exec /bin/sh "/net/mmx/fs/sda0/pcm4-wireless/entry\.sh" '
                            r'(backup|test|install|status|reset|firewall-restore|collect|'
                            r'carplay-install|carplay-alt-only|carplay-restore|carplay-status|wlan-status|wlan-enable|reboot)', last)
    if wired:
        lines[-1] = f'exec /bin/sh "{SD}/pcm4-select/select.sh" wired {wired[1]}'
    elif wireless:
        lines[-1] = f'exec /bin/sh "{SD}/pcm4-select/select.sh" wireless {wireless[1]}'
    elif last != f'exec /bin/sh "{SD}/pcm4ac-kit/sd-rw.sh"':
        raise ValueError(f"{name}: unexpected wrapper {last!r}")
    return ("\n".join(lines) + "\n").encode()


def universal_menu(menus, version):
    """One PCM4_CarPlay screen for every profile, plus Check firmware profile."""
    for region, body in menus.items():
        title = re.search(rb'label "CarPlay v[^"]* - ([^"]*)"', body)
        if not title or body != gem_menu(version, title[1].decode()):
            raise ValueError(f"{region}: the menu is not the v0.6.1 menu.")
    return gem_menu(version, "universal card", region_check=True)


def universal(output):
    """One card for every profile in UNIVERSAL; select.sh picks one on the unit."""
    built = {region: package(region, None) for region in UNIVERSAL}
    views = {region: files for region, (files, _) in built.items()}
    names = set().union(*views.values())
    card, overlay = {}, {region: {} for region in UNIVERSAL}
    for name in sorted(names):
        values = [views[region].get(name) for region in UNIVERSAL]
        if name.startswith("esd/") or name in REGION_DOCS:
            continue
        if None not in values and all(v == values[0] for v in values):
            card[name] = values[0]
            continue
        if not name.startswith(("pcm4ac-kit/", "pcm4-wireless/")) or not re.fullmatch(r"[A-Za-z0-9_./-]+", name):
            raise ValueError(f"{name}: region file outside the region trees")
        for region in UNIVERSAL:
            if views[region].get(name) is not None:
                overlay[region][name] = views[region][name]
    # The GEM shell: identical except the menu; the wrappers go through select.sh.
    esd = {name for name in names if name.startswith("esd/")}
    for name in sorted(esd - {MENU}):
        values = [views[region].get(name) for region in UNIVERSAL]
        if None in values or any(v != values[0] for v in values):
            raise ValueError(f"{name}: differs between regions")
        data, mode = values[0]
        if name.startswith(WRAPPERS) and name.endswith(".sh"):
            data = universal_wrapper(name, data)
        card[name] = (data, mode)
    version = shared_version(load_conf(REGIONS / "shared.conf", SHARED_KEYS))
    card[MENU] = (universal_menu({r: views[r][MENU][0] for r in UNIVERSAL}, version), views[UNIVERSAL[0]][MENU][1])
    card[WRAPPERS + "region-check.sh"] = (f'#!/bin/sh\nexec /bin/sh "{SD}/pcm4-select/select.sh" check\n'.encode(), EXEC)
    for name, source in SELECT_SCRIPTS.items():
        body = (HERE / source).read_bytes()
        shell_gate(source, body)
        card[SELECT + name] = (body, EXEC)
    for region, (files, conf) in built.items():
        base = f"{SELECT}profiles/{region}/"
        rows = []
        for name, (data, mode) in sorted(overlay[region].items()):
            card[base + "files/" + name] = (data, mode)
            rows.append(f"{digest(data)} {name}")
        card[base + "overlay.sha256"] = (("\n".join(rows) + "\n").encode(), DATA)
        card[base + "identity.manifest"] = files[PREFIX + "identity.manifest"]
        card[base + "profile.conf"] = (
            f"# Information only: the profile is chosen by identity.manifest.\nlabel={conf['label']} {conf['train']} {conf['mu']}\n".encode(), DATA)
        for doc in REGION_DOCS:
            card[base + doc] = files[doc]
        if files[PREFIX + "identity.manifest"] != overlay[region].get(PREFIX + "identity.manifest"):
            raise ValueError(f"{region}: identity.manifest is not a region file")
    version = shared_version(load_conf(REGIONS / "shared.conf", SHARED_KEYS))
    card["README.md"] = (UNIVERSAL_README.replace("{version}", version).encode(), DATA)
    card["README-INSTALL.md"] = (UNIVERSAL_INSTALL.encode(), DATA)
    # Each region, as select.sh activates it, must pass the release gate.
    for region in UNIVERSAL:
        view = activate(card, region)
        gate_wireless_release({name: data for name, (data, _) in view.items()}, SD)
        gate_release_rule(view)
    gate_names(card)
    if LEGACY_RESTORE:
        legacy_restore_card(card, version)
        gate_names(card)
    write_card(card, output)
    return card, built


def activate(card, region):
    """The SD tree select.sh leaves behind for one profile (host model)."""
    base = f"{SELECT}profiles/{region}/"
    view = {name: value for name, value in card.items() if name != "SHA256SUMS"}
    others = set()
    for name in view:
        if name.startswith(SELECT + "profiles/") and name.endswith("/overlay.sha256") and not name.startswith(base):
            others |= {line.split(" ", 1)[1] for line in view[name][0].decode().splitlines()}
    for line in view[base + "overlay.sha256"][0].decode().splitlines():
        sha, name = line.split(" ", 1)
        data, mode = view[base + "files/" + name]
        if digest(data) != sha:
            raise ValueError(f"{region}: overlay {name}")
        view[name] = (data, mode)
        others.discard(name)
    for name in others:
        view.pop(name, None)
    return view


CARD_README = """# PCM4 CarPlay v{version}: {label} {train} / {mu}

Wired CarPlay with the Alt Screen on the cluster, the CAR > CarPlay settings
page, and wireless CarPlay over the PCM Wi-Fi, for PCM4 {train} / {mu}
only. Every action checks the unit's firmware files first.

GEM, screen PCM4_CarPlay:

- Back up CarPlay recovery files
- Install or upgrade CarPlay (wired + wireless)
- Install Alt Screen only (wired CarPlay)
- Restore stock
- PCM4_CarPlay_Advanced: installed version and next step, last action
  result, collect logs, restore factory firewall, verify SD1 writes

Steps: README-INSTALL.md.
"""
CARD_INSTALL = """# Install, upgrade or restore (CarPlay v{version})

Copy the card contents to an SD card, insert it in SD1 and open GEM, screen
PCM4_CarPlay. Keep the engine running or a charger connected, and keep the
card in until the action says DONE or REFUSED. If GEM closes the screen, the
action goes on: see PCM4_CarPlay_Advanced, Last action result.

## First install

1. Back up CarPlay recovery files. Copy pcm4ac-kit/backups/ off the card.
2. Install or upgrade CarPlay. It installs wired CarPlay, the Alt Screen and
   the CarPlay settings page, and stages one wireless trial. Restart PCM.
3. Unplug USB and connect the iPhone wirelessly (pair it in the PCM
   Bluetooth menu and allow CarPlay on the iPhone).
4. While CarPlay shows over Wi-Fi, select Install or upgrade CarPlay again.
   Wireless is kept; no further restart.

A trial that does not reach a wireless session changes nothing permanent:
the next restart is wired CarPlay. Select Install or upgrade CarPlay again for
a new trial, or Restore stock.

## Upgrade

Select Install or upgrade CarPlay once and restart PCM once. Every installed
file is checked against the record of the install that put it there; then
the stock files go back, this version goes in, and wireless stays enabled and
paired. If a file differs from its record, nothing changes and the action
says so: use Restore stock, restart, then First install.

## Alt Screen only

Install Alt Screen only: wired CarPlay with the Alt Screen and the CarPlay
settings page, no wireless. An installed wireless CarPlay is removed first.
Restart PCM once.

## Restore stock

Puts back every original file (Bluetooth and CarPlay services, firewall,
wired CarPlay files) and removes the add-ons. Restart PCM once.

## PCM4_CarPlay_Advanced

- Installed version and next step
- Last action result
- Collect logs: pcm4ac-kit/logs/ on the card (no phone or car identifiers)
- Restore factory firewall: the firewall only, then restart
- Verify SD1 writes
"""
UNIVERSAL_README = """# PCM4 wireless CarPlay v{version}: universal card (MU0815, MU0816, MU0818, MU1022, MU1101, MU1302, MU1394, MU1476, MU1502)

One SD card for nine firmware profiles. Every PCM4 menu action first runs
pcm4-select/select.sh on MMX. It hashes every file listed in each profile's
pcm4-select/profiles/<profile>/identity.manifest (the firmware libraries,
binaries, HMI image, iAP2 config and PF profiles the CarPlay stack patches,
replaces, hooks or depends on; stock values plus this project's own installed
variants). A profile is used only when all its files exist and match; with no
match, or more than one, the action is refused before anything changes and
pcm4-select/detected.txt lists every file with match or mismatch per profile.

With one match, the first line on screen is "Region: ...", the profile's
region files are copied (and verified) into pcm4ac-kit/ and pcm4-wireless/ on
this card, the other profiles' region files are removed from there, and the
action runs exactly as on that region's own card. The other profiles' files
never reach the unit. The installed wireless runtime repeats the identity check
at every boot and stays on stock wired CarPlay if any file differs.

The region instructions are in pcm4-select/profiles/<profile>/README.md and
README-INSTALL.md. "Check firmware profile" only runs the check.
See docs/REGION_PORTING.md in the project for the file lists.
"""
UNIVERSAL_INSTALL = """# Install (universal card)

1. Copy the card contents to an SD card and open GEM, screen PCM4_CarPlay.
2. In PCM4_CarPlay_Advanced, run Check firmware profile. The first line must
   name your firmware. REFUSED means this card does not support the unit's
   files; nothing was changed (details in pcm4-select/detected.txt).
3. Follow pcm4-select/profiles/<profile>/README-INSTALL.md for the detected
   profile: Back up, Install or upgrade CarPlay, Install Alt Screen only,
   Restore stock. Every action checks the firmware again before it runs.
"""


def compare(output, reference):
    """Every difference between two cards, by path."""
    ours, theirs = checked_card(output), checked_card(reference)
    rows = []
    for name in sorted(set(ours) | set(theirs)):
        a, b = ours.get(name), theirs.get(name)
        if a is None:
            rows.append(("only-reference", name))
        elif b is None:
            rows.append(("only-new", name))
        elif a[0] != b[0]:
            rows.append(("differs", name))
        elif a[1] != b[1]:
            rows.append(("mode", name))
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--region", required=True, choices=sorted(p.stem for p in REGIONS.glob("*.conf")
                                                                   if p.stem != "shared") + ["all"])
    parser.add_argument("output", type=Path)
    parser.add_argument("--compare", type=Path, help="reference card; print every path that differs")
    parser.add_argument("--activate", nargs=2, metavar=("PROFILE", "UNIVERSAL_ZIP"),
                        help="with --region all: write OUTPUT as select.sh leaves UNIVERSAL_ZIP for PROFILE")
    parser.add_argument("--legacy-restore", action="store_true",
                        help="with --region all: the restore-only card for installs before 0.7.7")
    args = parser.parse_args()
    if args.legacy_restore:
        if args.region != "all" or args.activate:
            parser.error("--legacy-restore needs --region all")
        LEGACY_RESTORE = True
    if args.activate:
        if args.region != "all" or args.activate[0] not in UNIVERSAL:
            parser.error("--activate needs --region all and a universal profile")
        view = activate(checked_card(Path(args.activate[1])), args.activate[0])
        legacy = b" - legacy restore card\"" in view[MENU][0]
        write_card(view, args.output, gate=not legacy)
        print("activated", args.activate[0], digest(args.output.read_bytes()))
        raise SystemExit(0)
    if args.region == "all":
        card, built = universal(args.output)
        print("card", args.output.name, digest(args.output.read_bytes()))
        for region in UNIVERSAL:
            print(region, "identity.manifest", digest(card[f"{SELECT}profiles/{region}/identity.manifest"][0]),
                  "overlay files", len(card[f"{SELECT}profiles/{region}/overlay.sha256"][0].splitlines()))
        raise SystemExit(0)
    files, conf = package(args.region, args.output)
    print("card", args.output.name, digest(args.output.read_bytes()))
    for name in (DAEMON, HOOK, PREFIX + "wireless/libsi_adapter.so", PREFIX + "wireless/btstack",
                 PREFIX + "pcm4-vdata", PREFIX + "pcm4-iap2-vehicle", PREFIX + "pcm4-exlap-probe",
                 PREFIX + "libpcm4-iap2-rgd.so", PREFIX + "pcm4-mm-ipod", PREFIX + "pcm4ac-mdnsd",
                 PREFIX + "libpcm4-carplay.so", PREFIX + "wireless/smartphone_integrator",
                 PREFIX + "wireless/dio_manager", PREFIX + "region.conf"):
        if name in files:
            print(name[len(PREFIX):], digest(files[name][0]))
    print('add-on', digest(files[FULL + ADDON][0]))
    for name in ("pcm4ac-iap2-align.sh", "runtime.sh", "boot.sh", "collect-evidence.sh"):
        if PREFIX + name in files:
            print(name, digest(files[PREFIX + name][0]))
    if args.compare:
        for kind, name in compare(args.output, args.compare):
            print(kind, name)
