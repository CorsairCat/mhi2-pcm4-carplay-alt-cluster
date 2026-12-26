#!/usr/bin/env python3
"""Build the MU1502 wireless smartphone_integrator image from the MU1476 one.

    derive_mu1502_si.py MU1476_STOCK_SI MU1476_SI_IMAGE MU1502_STOCK_SI OUTPUT

The MU1502 stock smartphone_integrator is the MU1476 file with another
build-information block (date, build host, changelist); the SI patcher keys on
the MU1476 sha256 and refuses it. So the MU1476 patch is moved over, as
history/derive_p1502_base.py did for the first MU1502 base card (same checks):
  - every firmware difference lies inside the one build-information block;
  - the patch keeps 64 bytes away from every firmware difference;
  - MU1502 stock -> output differs exactly where MU1476 stock -> image does,
    and the appended cave page is the MU1476 one.
The four files are pinned by regions/mu1476.conf and regions/mu1502.conf
(factory_si_sha256, region_si_sha256). No firmware file is kept in the repository.
"""
import argparse
import hashlib
from pathlib import Path

REGIONS = Path(__file__).resolve().parent / "regions"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def conf_value(region, key):
    for line in (REGIONS / f"{region}.conf").read_text().splitlines():
        name, sep, value = line.partition("=")
        if sep and name == key:
            return value
    raise ValueError(f"{region}.conf: no {key}")


def runs(a, b):
    out, i, n = [], 0, min(len(a), len(b))
    while i < n:
        if a[i] != b[i]:
            j = i
            while j < n and a[j] != b[j]:
                j += 1
            out.append((i, j))
            i = j
        else:
            i += 1
    return out


def build_info_only(us, other):
    """Every difference lies between DATE= and TCID= of one build-information block."""
    if len(us) != len(other):
        raise ValueError("stock files: sizes differ")
    diffs = runs(us, other)
    start = us.find(b"\nDATE=")
    if not diffs or start < 0 or us.find(b"\nDATE=", start + 1) >= 0:
        raise ValueError("stock files: expected one build-information block")
    end = us.find(b"\nTCID=", start)
    if end < 0 or end - start > 512 or any(a < start or b > end for a, b in diffs):
        raise ValueError("stock files differ outside the build-information block")
    return diffs


def si_image(us_stock, us_image, stock):
    pins = ((us_stock, "mu1476", "factory_si_sha256"), (us_image, "mu1476", "region_si_sha256"),
            (stock, "mu1502", "factory_si_sha256"))
    for data, region, key in pins:
        if digest(data) != conf_value(region, key):
            raise ValueError(f"An input is not {region}.conf {key}.")
    firmware = build_info_only(us_stock, stock)
    patch = runs(us_stock, us_image)
    near = {i + k for a, b in firmware for i in range(a, b) for k in range(-64, 65)}
    if any(i in near for a, b in patch for i in range(a, b)):
        raise ValueError("The SI patch is near a firmware difference.")
    out = bytearray(us_image)
    for a, b in firmware:
        out[a:b] = stock[a:b]
    out = bytes(out)
    if runs(stock, out) != patch or out[len(stock):] != us_image[len(us_stock):]:
        raise ValueError("The moved SI patch differs from the MU1476 one.")
    if digest(out) != conf_value("mu1502", "region_si_sha256"):
        raise ValueError(f"The image {digest(out)} is not mu1502.conf region_si_sha256.")
    return out


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("mu1476_stock_si", "mu1476_si_image", "mu1502_stock_si", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    image = si_image(args.mu1476_stock_si.read_bytes(), args.mu1476_si_image.read_bytes(),
                     args.mu1502_stock_si.read_bytes())
    args.output.write_bytes(image)
    print("smartphone_integrator", digest(image))
