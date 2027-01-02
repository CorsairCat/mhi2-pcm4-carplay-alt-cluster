"""Card parts and build checks shared by package_region.py (0.7.0).

Until 0.6.17 package_region.py imported these from the per-iteration
packagers package_cn_a12.py ... package_cn_a21.py (now in history/), each
of which chained the checks of the one before it. They are gathered here
unchanged in effect: the same names, the same jar and binary checks.
"""
from io import BytesIO
import re
from zipfile import ZipFile

from package import digest
from wired_names import FULL, WIRED, jar_names

PREFIX = "pcm4-wireless/"
ADDON = "pcm4-cluster-addon.jar"
REGISTRY = WIRED + "known-variants.manifest"
RECORD = WIRED + "BUILD_RECORD.json"
HOOK = PREFIX + "libcarplay_hook.so"
DAEMON = PREFIX + "wireless-daemon"

TM = "de/audi/app/terminalmode/"
STATE = TM + "device/TMDeviceControl$SM$BaseState$"
SERVICE_MANAGER = TM + "osgi/ServiceManagerImpl.class"
BTDSI = TM + "bt/dsi/BTDSIController.class"
BUSY = STATE + "DiscoveredState$Busy.class"

PROBE = "local/pcm4/Pcm4acSmiProbe.class"
FIX = "local/pcm4/Pcm4acWirelessFix.class"
BTPROBE = "local/pcm4/Pcm4acBluetoothProbe.class"
MOTION_HELPER = "local/pcm4/Pcm4acVehicleMotion.class"
PAGE_PREFIX = "local/pcm4/Pcm4acPage"
# 0.7.20: the settings page seam (PatchPage) in the stock CarScreenFactory. A
# firmware whose stock class differs from MU1476's (MU1022: trip page) ships
# its own build; it may differ from the base card's only as another page build.
PAGE_FACTORY = "de/audi/tghu/car/hmi/porschehigh/CarScreenFactory.class"
VEHICLE = {
    "local/pcm4/Pcm4acVehicleData.class",
    "local/pcm4/Pcm4acVehicleData$Kombi.class",
    "local/pcm4/Pcm4acVehicleData$General.class",
    "local/pcm4/Pcm4acVehicleData$Dynamic.class",
    "local/pcm4/Pcm4acVehicleData$Bluetooth.class",
    "local/pcm4/Pcm4acBluetoothAdapter.class",
    "local/pcm4/Pcm4acVehicleData$Sound.class",
    "local/pcm4/Pcm4acSoundAdapter.class",
    "local/pcm4/Pcm4acKombiAdapter.class",
    "local/pcm4/Pcm4acGeneralAdapter.class",
    "local/pcm4/Pcm4acVehicleStatesAdapter.class",
}
# The stock terminalmode classes every add-on hooks (A12); package_region.py
# adds the later ones per build.
HOOKED = {
    TM + "dsi/smartphoneintegration/SmartphoneIntegrationDSILifecycleController$SmartphoneIntegrationDSIListener.class",
    TM + "device/TMDeviceControl.class",
    STATE + "NotDiscoveredState.class",
    STATE + "DiscoveredState.class",
    STATE + "DiscoveredState$ReadyForConnect.class",
    STATE + "DiscoveredState$Busy$SubsystemActive$ActivatingSubsystem.class",
    TM + "smartphone/carplay/CarPlayDSIManager.class",
    TM + "hmi/NewDeviceHMIHandler.class",
    TM + "AutomaticDeviceActivator$EventListener.class",
    TM + "AutomaticDeviceActivator$LastModeTracker.class",
    TM + "smartphone/AbstractDSISmartphoneManager.class",
    TM + "SmartphoneManager.class",
}
HELPERS = (b"local/pcm4/Pcm4acSmiProbe", b"local/pcm4/Pcm4acWirelessFix", b"local/pcm4/Pcm4acBluetoothProbe",
           b"local/pcm4/Pcm4acVehicleData", b"local/pcm4/ClusterZoom", b"local/pcm4/Pcm4acBootAudio",
           b"local/pcm4/Pcm4acPairWindow", b"local/pcm4/Pcm4acCarplaySkip",   # 0.7.17: cluster skip (CN family)
           b"local/pcm4/Pcm4acClusterSource",   # 0.7.19: cluster CarPlay source (wireless)
           b"local/pcm4/Pcm4acNaviGuard")   # 0.8.5: route guidance while CarPlay owns navigation

ARM = (b"\x7fELF\x01\x01", b"\x28\x00")
UNAVAILABLE = re.compile(rb"\b(?:cmp|date|hexdump|od|printf|rmdir|tr|xxd)\b")


def update_payload_manifest(files, new_names=()):
    """Rebuild pcm4-wireless/payload.sha256 over its names plus new_names."""
    manifest = PREFIX + "payload.sha256"
    names = {line.split("  ", 1)[1] for line in files[manifest][0].decode().splitlines()}
    names.update(new_names)
    files[manifest] = (
        "".join(f"{digest(files[PREFIX + name][0])}  {name}\n" for name in sorted(names)).encode(),
        files[manifest][1],
    )


def arm_elf(data, label, markers, absent=()):
    if not data.startswith(ARM[0]) or data[18:20] != ARM[1]:
        raise ValueError(f"{label}: expected a QNX ARM ELF.")
    missing = [m.decode() for m in markers if m not in data]
    if missing or any(m in data for m in absent):
        raise ValueError(f"{label}: unexpected build (missing {missing}).")
    return data


def shell_gate(name, data):
    """The unit's shell has no cmp, date, printf, rmdir or tr."""
    for number, line in enumerate(data.splitlines(), 1):
        if line.lstrip().startswith(b"#"):
            continue
        found = UNAVAILABLE.search(line)
        if found:
            raise ValueError(f"{name}:{number} uses {found[0].decode()!r}, which the unit lacks.")


def replace_callback(files, jar, extra_hooked=frozenset(), extra_helpers=frozenset()):
    """Swap in a rebuilt callback add-on. Only the hooked stock classes and
    our helpers may differ from the base card's add-on (compared under its
    0.7.0 class names, wired_names.jar_names)."""
    path = FULL
    old, mode = files[path + ADDON]
    new = jar.read_bytes()
    hooked = HOOKED | set(extra_hooked)
    with ZipFile(BytesIO(jar_names(old))) as source, ZipFile(BytesIO(new)) as built:
        names = source.namelist()
        ours = hooked | {PROBE, FIX, PAGE_FACTORY} | set(extra_helpers)
        if set(built.namelist()) != set(names) | ours or not ours <= set(built.namelist()):
            raise ValueError("The wired add-on entries differ from the base add-on plus our classes.")
        changed = {name for name in built.namelist()
                   if name not in names or source.read(name) != built.read(name)}
        if not changed or not changed <= ours:
            raise ValueError(f"The wired add-on changes more than the SMI hooks: {sorted(changed - ours)}")
        if PAGE_FACTORY in changed:
            data = built.read(PAGE_FACTORY)
            if data[7] != 48 or b"PCM4AC_PAGE_PATCH" not in data or b"local/pcm4/Pcm4acPage" not in data:
                raise ValueError(f"{PAGE_FACTORY} differs from the base add-on and is not a page build.")
        for name in hooked:
            data = built.read(name)
            if data[7] != 48 or not any(helper in data for helper in HELPERS):
                raise ValueError(f"The wired hooked class {name} is not a Java 1.4 hooked class.")
        if b"smi probe class loaded enabled=" not in built.read(PROBE):
            raise ValueError("The wired SMI probe lacks the unconditional class-load line.")
    old_digest, new_digest = digest(old), digest(new)
    files[path + ADDON] = (new, mode)
    for name in ("manifest", "SHA256SUMS"):
        data, entry_mode = files[path + name]
        if data.count(old_digest.encode()) != 1:
            raise ValueError(f"The base wired add-on hash is missing from {name}.")
        files[path + name] = (data.replace(old_digest.encode(), new_digest.encode()), entry_mode)
    data, entry_mode = files[REGISTRY]
    line = f"/mnt/app/eso/hmi/lsd/jars/{ADDON}|{new_digest}\n".encode()
    if line not in data:
        # Earlier hashes stay, so an installed older add-on is a known upgrade.
        files[REGISTRY] = (data + line, entry_mode)
    return new_digest, digest(files[path + "manifest"][0])


def _require(jar, name, data, markers):
    for marker in markers:
        if marker not in data:
            raise ValueError(f"{jar}: {name} lacks {marker.decode()!r}.")


def jar_text(jar):
    with ZipFile(BytesIO(jar.read_bytes())) as built:
        return {name: built.read(name) for name in built.namelist() if name.endswith(".class")}


def check_jar(jar):
    """Every check the A18 ... A21 packagers made on a rebuilt HMI add-on."""
    classes = jar_text(jar)
    data = classes["local/pcm4/Pcm4acVehicleData.class"]
    # Vehicle data helpers and their start (A18).
    for name in VEHICLE:
        if classes[name][7] != 48:
            raise ValueError(f"{jar}: {name} is not Java 1.4 bytecode.")
    _require(jar, "Pcm4acVehicleData$Bluetooth", classes["local/pcm4/Pcm4acVehicleData$Bluetooth.class"],
             (b"updateUserFriendlyName",))
    manager = classes[SERVICE_MANAGER]
    if manager[7] != 48 or b"local/pcm4/Pcm4acVehicleData" not in manager:
        raise ValueError(f"{jar}: ServiceManagerImpl does not start Pcm4acVehicleData.")
    _require(jar, "Pcm4acVehicleData", data, (b"/tmp/pcm4-vehicle.bin", b"vehicle-data.disabled", b"pcm4-vehicle",
                                          b"/tmp/pcm4-bt-name", b"DSIBluetooth"))
    _require(jar, BTDSI, classes[BTDSI], (b"local/pcm4/Pcm4acBluetoothProbe",))
    # Vehicle data service snapshot (A19).
    _require(jar, "Pcm4acVehicleData", data, (b"/tmp/pcm4-vdata.bin", b"motion check", b"probe updates/min"))
    _require(jar, "Pcm4acVehicleData$Dynamic", classes["local/pcm4/Pcm4acVehicleData$Dynamic.class"],
             (b"updateDynamicVehicleInfoHighFrequent",))
    # Car name and known-phone popup (A20).
    _require(jar, "Pcm4acVehicleData", data, (b"rename unavailable", b"bluetoothName"))
    _require(jar, BTPROBE, classes[BTPROBE], (b"userFriendlyName", b"Bluetooth name notification requested"))
    _require(jar, FIX, classes[FIX], (b"/mnt/persist/pcm4-wireless/wireless_policy.conf", b"new-device popup skipped"))
    _require(jar, BTDSI, classes[BTDSI], (b"userFriendlyName", b"local/pcm4/Pcm4acBluetoothProbe"))
    # Stale device-gone and PCM delete (A20 r6).
    _require(jar, BUSY, classes[BUSY], (b"staleGone", b"local/pcm4/Pcm4acWirelessFix"))
    _require(jar, FIX, classes[FIX], (b"stale device-gone dropped in ",))
    _require(jar, BTDSI, classes[BTDSI], (b"reconnectIndicator", b"btState"))
    _require(jar, BTPROBE, classes[BTPROBE], (b"/tmp/carplay_bt_forget", b"phone deleted from the PCM list",
                                              b" profiles 0x"))
    if classes[BUSY][7] != 48:
        raise ValueError(f"{jar}: {BUSY} is not Java 1.4.")
    # Motion helper, Java 1.4 everywhere and the settings page (A21).
    if MOTION_HELPER not in classes:
        raise ValueError(f"{jar}: {MOTION_HELPER} is missing.")
    vehicle = b"".join(data for name, data in classes.items() if name.startswith("local/pcm4/Pcm4acVehicle"))
    for marker in (b"/tmp/pcm4-motion.bin", b"PVM1", b"/tmp/pcm4-motion-calibration"):
        if marker not in vehicle:
            raise ValueError(f"{jar}: the vehicle classes lack {marker.decode()!r}.")
    for name, body in classes.items():
        if name.startswith("local/pcm4/") and body[7] != 48:
            raise ValueError(f"{jar}: {name} is not Java 1.4.")
    page = b"".join(body for name, body in classes.items() if name.startswith(PAGE_PREFIX))
    for marker in (b"/tmp/pcm4-flags-request", b"/tmp/pcm4-flags-state", b"Vehicle data",
                   b"Car app", b"Motion data", b"Turn guidance",  # 0.6.7 short labels
                   b"Wireless start wait",  # 0.7.9 row; 0.7.11 shipped without it (stale base jar)
                   b"Wi-Fi video bundling", b"aggr",  # 0.8.4 switch
                   b"CarPlay before navigation", b"early",  # 0.8.5 switch
                   b"Buffered music (5.1 Atmos)", b"/tmp/pcm4-amplifier", b"spatialok"):  # buffered music switch
        if marker not in page:
            raise ValueError(f"{jar}: Pcm4acPage lacks {marker.decode()!r}.")
    # 0.8.6: the 0.7.18 Navigation start wait row is gone (a stale jar still has it).
    for marker in (b"Navigation start wait", b"navwait"):
        if marker in page:
            raise ValueError(f"{jar}: Pcm4acPage still has {marker.decode()!r} (removed in 0.8.6).")
    # 0.8.5: the CarPlay app started flag (daemon start gate) and the route guidance guard.
    _require(jar, PROBE, classes[PROBE], (b"/tmp/pcm4-carplay-app-started",))
    guard = "local/pcm4/Pcm4acNaviGuard.class"
    if guard not in classes:
        raise ValueError(f"{jar}: {guard} is missing.")
    guards = b"".join(body for name, body in classes.items() if name.startswith("local/pcm4/Pcm4acNaviGuard"))
    _require(jar, guard, guards, (b"/mnt/persist/pcm4-wireless/startup-before-navi.enabled", b"stopRouteGuidance"))


def helpers_for(files, jar, extra):
    """The rebuilt helper classes: vehicle data, the Bluetooth probe, the motion
    helper, extra (from the HMI handoff), and every settings page class
    of the old and new add-on."""
    names = set(VEHICLE) | {BTPROBE, BTPROBE.replace(".class", "$Event.class"), MOTION_HELPER} | set(extra)
    old = jar_names(files[FULL + ADDON][0])
    with ZipFile(BytesIO(old)) as source, ZipFile(BytesIO(jar.read_bytes())) as built:
        names |= {n for n in source.namelist() + built.namelist() if n.startswith(PAGE_PREFIX)}
    with ZipFile(BytesIO(jar.read_bytes())) as built:
        present = set(built.namelist())
    return {name for name in names if name in present}
