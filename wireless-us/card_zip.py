"""Read and write verified SD card archives (package_region.py).

The older wired + wireless combiner that lived here is history/card_zip_combined.py.
"""
from pathlib import PurePosixPath
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from gem_gate import gate_wireless_release
from package import SD, digest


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


def write_card(files, output, gate=True):
    # gate=False only for a host test view of the legacy restore card
    # (package_region.py --activate): its payload was gated before the install
    # items were taken off, and the GEM gate exercises Install.
    if gate and "pcm4-wireless/payload.sha256" in files:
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
