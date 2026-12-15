#!/usr/bin/env python3
"""Combine verified regional wired and wireless releases into one SD card."""
import argparse
import json
from pathlib import Path, PurePosixPath
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from gem_gate import gate_wireless_release
from package import HERE, PROFILES, SD, digest


COMBINED = {
    "cn-k0816-mu0815": ("PCM4_CN_CarPlay", "CN_MU0815_COMBINED_SD.md"),
    "us-mu1476": ("PCM4_US_CarPlay", "US_MU1476_COMBINED_SD.md"),
}


def refresh_wired_cleanup(files):
    name = "pcm4-tests/stage6/complete.sh"
    script, mode = files[name]
    old = b'if [ -n "$lock" ]; then rmdir "$lock" || result=2; fi'
    new = b'if [ -n "$lock" ]; then rm -rf "$lock" || result=2; fi'
    if script.count(old) == 1 and new not in script:
        files[name] = (script.replace(old, new), mode)
    elif old in script or script.count(new) != 1:
        raise ValueError("Expected exactly one wired install lock cleanup.")


def checked_card(path, wrapped=False):
    files = {}
    wrapper = None
    with ZipFile(path) as archive:
        for entry in archive.infolist():
            parts = PurePosixPath(entry.filename).parts
            if not parts or parts[0] == "/" or ".." in parts or entry.is_dir():
                raise ValueError(f"Unexpected archive path {entry.filename}")
            if wrapped:
                wrapper = wrapper or parts[0]
                if parts[0] != wrapper:
                    raise ValueError("Wired files must share one SD root.")
                parts = parts[1:]
            name = "/".join(parts)
            if not name or name in files:
                raise ValueError(f"Unexpected archive member {entry.filename}")
            files[name] = (archive.read(entry), entry.external_attr)
    manifest = dict(
        (name, checksum)
        for checksum, name in (
            line.split("  ", 1) for line in files.pop("SHA256SUMS")[0].decode().splitlines()
        )
    )
    if manifest != {name: digest(data) for name, (data, _) in files.items()}:
        raise ValueError(f"Archive checksums differ for {path}.")
    return files


def combined_files(wired_path, wireless_path, page_jar, profile):
    wired = checked_card(wired_path, wrapped=True)
    wireless = checked_card(wireless_path)
    factory, stock_dio, wired_dio, _ = PROFILES[profile]
    screen, readme = COMBINED[profile]
    expected_factory = {
        f"{checksum}  {name}" for name, checksum in factory.items()
    } | {f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}"}
    if set(wireless["pcm4-wireless/factory.sha256"][0].decode().splitlines()) != expected_factory:
        raise ValueError(f"The wireless input does not match {profile}.")
    for variant in ("stage6", "stage7"):
        if digest(wired[f"pcm4-tests/{variant}/full/dio_manager"][0]) != wired_dio:
            raise ValueError("Wired release has an unexpected DIO image.")

    menu_name = "esd/Launcher-sda0.esd"
    menu, mode = wired[menu_name]
    wireless_menu = wireless.pop(menu_name)[0]
    if b"screen PCM4_Wireless_CarPlay main\r\n" not in wireless_menu:
        raise ValueError("Wireless action screen is missing.")
    new_screen = f"screen {screen} main\r\n\r\n".encode()
    for script, label in (
        ("pcm4-wireless-backup.sh", "Back up CarPlay recovery files"),
        ("pcm4-stage7-install-all.sh", "Install Wired CarPlay + Alt Screen"),
        ("pcm4-stage6-install-all.sh", "Install Alt Screen without CAR page"),
        ("pcm4-stage7-revert-stock.sh", "Restore Stock CarPlay Files"),
    ):
        new_screen += (
            f'script\r\n    value sys 1 0x0100 "{SD}/esd/scripts/{script}"\r\n'
            f'    label "{label}"\r\n\r\n'
        ).encode()
    wired[menu_name] = (menu.rstrip(b"\r\n") + b"\r\n\r\n" + new_screen + wireless_menu.split(b"\r\n\r\n", 1)[1], mode)
    backup, mode = wireless["esd/scripts/pcm4-wireless-test.sh"]
    wireless["esd/scripts/pcm4-wireless-backup.sh"] = (
        backup.replace(b"pcm4-wireless-test.sh", b"pcm4-wireless-backup.sh").replace(
            b"/pcm4-wireless/manage.sh\" test\n", b"/pcm4-wireless/manage.sh\" backup\n"
        ), mode
    )
    wireless["pcm4-wireless/manage.sh"] = (
        (HERE / "manage.sh").read_bytes(), wireless["pcm4-wireless/manage.sh"][1]
    )
    wireless["README.md"] = (
        (HERE.parent / "docs" / readme).read_bytes(), wireless["README.md"][1]
    )
    if wired.keys() & wireless.keys():
        raise ValueError("A wired and a wireless file use the same SD path.")
    wired.update(wireless)

    install_name = "pcm4-tests/stage6/complete.sh"
    install, mode = wired[install_name]
    mount_scope = b"""if [ -z "$prefix" ]; then
    mount -uw /mnt/app || exit 2
    trap 'readonly_app || exit 2' EXIT
fi"""
    combined_scope = b"""lock=
app_writable=0
cleanup(){
    result=$?
    if [ "$app_writable" = 1 ]; then readonly_app || result=2; fi
    if [ -n "$lock" ]; then rm -rf "$lock" || result=2; fi
    exit "$result"
}
case "${1-}" in
  stage6-install-all|stage7-install-all|stage6-revert-stock|stage7-revert-stock)
    run=$prefix/ramdisk/var/run
    lock=$run/.pcm4-wireless-install
    mkdir "$lock" || fail 'Another CarPlay action is running.'
    trap cleanup EXIT
    trap 'exit 2' HUP INT TERM
    for path in "$prefix/mnt/app/root/pcm4-wireless" "$prefix/mnt/persist/pcm4-wireless" \\
                "$run/pcm4-wireless/active" "$run/pcm4-wireless/runtime.pid"; do
        [ ! -e "$path" ] && [ ! -L "$path" ] ||
            fail 'Reset wireless and restart PCM before changing the wired installation.'
    done
    ;;
esac
if [ -z "$prefix" ]; then
    mount -uw /mnt/app || exit 2
    app_writable=1
    trap cleanup EXIT
fi"""
    if install.count(mount_scope) != 1:
        raise ValueError("The wired installer mount scope has changed.")
    wired[install_name] = (install.replace(mount_scope, combined_scope), mode)

    page = "pcm4-tests/stage7/full/"
    jar_name = "pcm4-cluster-addon.jar"
    old_jar, jar_mode = wired[page + jar_name]
    new_jar = page_jar.read_bytes()
    old_digest, new_digest = digest(old_jar), digest(new_jar)
    if old_digest == new_digest:
        raise ValueError("The rebuilt CAR settings JAR matches the input release.")
    wired[page + jar_name] = (new_jar, jar_mode)
    manifest, mode = wired[page + "manifest"]
    if manifest.count(old_digest.encode()) != 1:
        raise ValueError("The original CAR settings JAR is missing from the manifest.")
    manifest = manifest.replace(old_digest.encode(), new_digest.encode())
    wired[page + "manifest"] = (manifest, mode)
    checksums_name = page + "SHA256SUMS"
    _, mode = wired[checksums_name]
    checksums = "".join(
        f"{digest(data)}  {name.removeprefix(page)}\n"
        for name, (data, _) in sorted(wired.items())
        if name.startswith(page) and name != checksums_name
    )
    wired[checksums_name] = (checksums.encode(), mode)
    registry_name = "pcm4-tests/stage6/known-variants.manifest"
    registry, mode = wired[registry_name]
    registry += f"/mnt/app/eso/hmi/lsd/jars/{jar_name}|{new_digest}\n".encode()
    wired[registry_name] = (registry, mode)
    record_name = "pcm4-tests/stage6/BUILD_RECORD.json"
    record, mode = wired[record_name]
    record = json.loads(record)
    record.update(stage7_manifest_sha256=digest(manifest), stage7_jar_sha256=new_digest)
    wired[record_name] = ((json.dumps(record, indent=2) + "\n").encode(), mode)

    return wired


def combine(wired_path, wireless_path, page_jar, output, profile="cn-k0816-mu0815"):
    write_card(combined_files(wired_path, wireless_path, page_jar, profile), output)


def write_card(files, output):
    if "pcm4-wireless/payload.sha256" in files:
        gate_wireless_release({name: data for name, (data, _) in files.items()}, SD)
    checksums = "".join(f"{digest(data)}  {name}\n" for name, (data, _) in sorted(files.items()))
    files["SHA256SUMS"] = (checksums.encode(), 0o100644 << 16)
    with ZipFile(output, "x", compression=ZIP_DEFLATED) as archive:
        for name, (data, mode) in sorted(files.items()):
            entry = ZipInfo(name)
            entry.create_system = 3
            entry.external_attr = mode
            archive.writestr(entry, data, compress_type=ZIP_DEFLATED)
    checked_card(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("wired", type=Path)
    parser.add_argument("wireless", type=Path)
    parser.add_argument("page_jar", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--profile", choices=COMBINED, default="cn-k0816-mu0815")
    args = parser.parse_args()
    combine(args.wired, args.wireless, args.page_jar, args.output, args.profile)
