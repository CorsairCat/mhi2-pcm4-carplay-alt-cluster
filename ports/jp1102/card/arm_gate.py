"""Check the actual QNX link results in addition to the runtime archive."""

import io
import os
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(os.environ["JP1102_LAB"]) / ".tools/elf"))
from elftools.elf.elffile import ELFFile


def check_runtime(path):
    # Each release uses Zig's runtime with a single provider for the ARM copy.
    defs = []
    with path.open("rb") as f:
        if f.read(8) != b"!<arch>\n":
            raise ValueError("bad runtime archive")
        while header := f.read(60):
            size = int(header[48:58])
            body = f.read(size)
            f.read(size & 1)
            if not body.startswith(b"\x7fELF"):
                continue
            elf = ELFFile(io.BytesIO(body))
            symbols = elf.get_section_by_name(".symtab")
            if not symbols:
                continue
            for s in symbols.iter_symbols():
                if s.name != "__aeabi_memcpy" or s["st_shndx"] == "SHN_UNDEF":
                    continue
                rel = elf.get_section_by_name(".rel.text.__aeabi_memcpy")
                sym = elf.get_section(rel["sh_link"])
                defs.append([sym.get_symbol(r["r_info_sym"]).name for r in rel.iter_relocations()])
    if defs != [["memcpy"]]:
        raise ValueError(f"unsafe or ambiguous ARM memcpy implementation: {defs}")


def check_link(buf, name):
    elf = ELFFile(io.BytesIO(buf))
    tab = elf.get_section_by_name(".symtab")
    if not tab or elf["e_machine"] != "EM_ARM" or not elf.little_endian:
        raise ValueError(name)
    table = {
        s.name: s
        for s in tab.iter_symbols()
        if isinstance(s["st_shndx"], int) and s["st_info"]["type"] == "STT_FUNC"
    }
    checked = []
    for key, s in table.items():
        if not (key.startswith("__aeabi_") or key in ("memcpy", "memmove", "memset")):
            continue
        checked.append(key)
        seen = set()
        addr = s["st_value"]
        while True:
            if addr in seen:
                raise ValueError(f"{name}: cycle in {key} at {addr:#x}")
            seen.add(addr)
            if addr & 1:
                break  # ARM-only compiler-rt. Other objects can contain Thumb.
            pos = next(elf.address_offsets(addr, 4), None)
            if pos is None:
                raise ValueError(f"{name}: unmapped {key}")
            word = struct.unpack_from("<I", buf, pos)[0]
            if word >> 24 != 0xEA:
                break
            addr += 8 + ((word & 0x7FFFFF) - (word & 0x800000)) * 4
    if Path(name).name in ("libpcm4-carplay.so", "pcm4-projection-runtime"):
        if not {"__aeabi_memcpy", "__aeabi_memcpy8", "memcpy"} <= set(checked):
            raise ValueError(f"{name}: missing ARM copy providers")
    return sorted(checked)
