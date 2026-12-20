#!/usr/bin/env python3
"""Rebuild the CN A21 card as A21 r2: only the CarPlay car name changes.

Rule (cn-iap2-align.sh resolve_name):
  - the PCM Bluetooth name exactly as set in the PCM (one printable line,
    at most 32 bytes, no quotes or backslashes);
  - only while it is the factory name ("PORSCHE BT " and four letters or
    digits, any case) is the model family added: "PORSCHE BT 1234 - Macan";
  - a renamed Bluetooth name is used as set, never with a suffix;
  - no valid Bluetooth name: "Porsche PCM <MAC id> - <family>";
  - family: the first word of the HMI model (/tmp/pcm4-car-model) if it is
    911, Cayman, Boxster, Macan, Cayenne or Panamera, kept in car-family for
    connections before the HMI has written it; no family or over 32 bytes:
    no suffix. The HMI car model is no longer part of the name otherwise.
The keeper still re-reads the name for each connection; car-name.disabled
turns naming off; car-name-bt is accepted and does nothing.

Changed on the card: cn-iap2-align.sh, the car-name section of
collect-evidence.sh (source and length only), payload.sha256, README.md and
SHA256SUMS. Everything else is the A21 card byte for byte.
"""
import argparse
from pathlib import Path

from combine_cn import checked_card, write_card
from package import HERE, digest
from package_cn_a14 import PREFIX
from package_cn_a20 import shell_gate
from refresh_qnx_shell import update_payload_manifest

A21_SHA = "e6c1c83978c53ac5104533021ddecdde68acc68f7d77ea8e16744dabd960efc6"
ALIGN = PREFIX + "cn-iap2-align.sh"
EVIDENCE = PREFIX + "collect-evidence.sh"
NAME_MARKERS = (b"factory_bt()", b"family_of()", b"Panamera", b"name-source)")
OLD_START = b'    # r7: the car name is "<model> <id>".'
NEW_START = b"    # Car name (A21 r2):"
END = b'    grep -h "car model" "$prefix/tmp/pcm4-vehicle-hmi.log"'


def section(data, start):
    a = data.index(start)
    return a, data.index(END, a)


def package(source, output):
    if digest(source.read_bytes()) != A21_SHA:
        raise ValueError("Expected the CN A21 card as the source.")
    files = checked_card(source)

    align = (HERE / "cn-iap2-align.sh").read_bytes()
    if not all(m in align for m in NAME_MARKERS) or b"car-name2" in align.split(b"set -u", 1)[1]:
        raise ValueError("cn-iap2-align.sh does not carry the A21 r2 name rule.")
    shell_gate("cn-iap2-align.sh", align)

    old_ev = files[EVIDENCE][0]
    repo_ev = (HERE / "collect-evidence.sh").read_bytes()
    a, b = section(old_ev, OLD_START)
    c, d = section(repo_ev, NEW_START)
    evidence = old_ev[:a] + repo_ev[c:d] + old_ev[b:]
    if b"name-source" not in evidence or b"car-name2" in evidence:
        raise ValueError("collect-evidence.sh: name section not replaced.")
    shell_gate("collect-evidence.sh", evidence)

    for name, data in ((ALIGN, align), (EVIDENCE, evidence)):
        old, mode = files[name]
        if old == data:
            raise ValueError(f"{name}: already this script.")
        files[name] = (data, mode)
    update_payload_manifest(files)
    readme, mode = files["README.md"]
    files["README.md"] = (readme + b"""

## CN A21 r2

Same as A21 except the CarPlay car name. The name is the PCM Bluetooth name
exactly as set in the PCM. While it is still the factory name ("PORSCHE BT
1234") the model family is added: "PORSCHE BT 1234 - Macan" (911, Cayman,
Boxster, Macan, Cayenne or Panamera; never the variant). A renamed Bluetooth
name is used as set. Without a readable Bluetooth name: "Porsche PCM <id> -
<family>". Renaming the PCM Bluetooth name applies at the next connection.
Evidence reports only where the name came from and its length.

Install Wireless CarPlay from this card (the wired add-on is unchanged).
""", mode)
    write_card(files, output)
    print("cn-iap2-align.sh", digest(align))
    print("collect-evidence.sh", digest(evidence))
    print("card", output.name, digest(output.read_bytes()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    package(args.source, args.output)
