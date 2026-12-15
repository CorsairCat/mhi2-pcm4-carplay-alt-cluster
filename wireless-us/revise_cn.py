#!/usr/bin/env python3
"""Package a full SD card with the isolated wireless firewall and session check."""
import argparse
from pathlib import Path

from combine_cn import COMBINED, checked_card, combined_files, write_card
from gem_r2 import add_gem_logging
from refresh_qnx_shell import refresh_qnx_shell
from package import HERE, PROFILES, digest


def revise(source, adapter, output, profile="cn-k0816-mu0815", wired=None, page_jar=None):
    files = combined_files(wired, source, page_jar, profile) if wired else checked_card(source)
    prefix = "pcm4-wireless/"
    factory, stock_dio, wired_dio, _ = PROFILES[profile]
    screen, readme = COMBINED[profile]
    expected_factory = {
        f"{checksum}  {name}" for name, checksum in factory.items()
    } | {f"{stock_dio}  eso/bin/apps/dio_manager  {wired_dio}"}
    factory = files[prefix + "factory.sha256"][0].decode().splitlines()
    if set(factory) != expected_factory or f"screen {screen} main\r\n" not in files["esd/Launcher-sda0.esd"][0].decode():
        raise ValueError(f"The combined card does not match {profile}.")
    native = adapter.read_bytes()
    if not native.startswith(b"\x7fELF\x01\x01") or native[18:20] != b"\x28\x00" or (
        b"/ramdisk/var/run/pcm4-wireless/session.verified\0" not in native
    ):
        raise ValueError("The rebuilt ARM SI adapter lacks the session receipt.")
    changes = {
        "boot.sh": HERE / "boot.sh",
        "manage.sh": HERE / "manage.sh",
        "runtime.sh": HERE / "cn-runtime.sh",
        "cn-firewall.sh": HERE / "cn-firewall.sh",
        "cn-firewall.awk": HERE / "cn-firewall.awk",
        "cn-firewall.rules": HERE / "cn-firewall.rules",
        "wireless/libsi_adapter.so": adapter,
    }
    for name, path in changes.items():
        mode = 0o100644 if path.suffix in (".awk", ".rules") else 0o100755
        files[prefix + name] = (path.read_bytes(), mode << 16)
    files.pop(prefix + "filter.awk")
    files.pop(prefix + "wireless_si_runtime.sh")
    name = prefix + "payload.sha256"
    manifest = {row.split("  ", 1)[1] for row in files[name][0].decode().splitlines()}
    manifest -= {"filter.awk", "wireless_si_runtime.sh"}
    manifest |= changes.keys() - {"manage.sh"}
    files[name] = ("".join(
        f"{digest(files[prefix + path][0])}  {path}\n" for path in sorted(manifest)
    ).encode(), files[name][1])
    files["README.md"] = (
        (HERE.parent / "docs" / readme).read_bytes(), files["README.md"][1]
    )
    add_gem_logging(files)
    refresh_qnx_shell(files)
    write_card(files, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "adapter", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--profile", choices=COMBINED, default="cn-k0816-mu0815")
    parser.add_argument("--wired", type=Path)
    parser.add_argument("--page-jar", type=Path)
    args = parser.parse_args()
    if (args.wired is None) != (args.page_jar is None):
        parser.error("--wired and --page-jar must be supplied together")
    revise(args.source, args.adapter, args.output, args.profile, args.wired, args.page_jar)
