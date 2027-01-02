#!/usr/bin/env python3
"""0.8.5 "CarPlay before navigation": the stock HMI start-up list with only the
CarPlay app (TerminalMode) moved to right after Search.

The stock HMI starts the apps in hmi_startup.json's LastmodeOrder one after the
other and waits for each; Search comes right before Navi in every supported
firmware, TerminalMode 22nd or 23rd. The stock lsd.sh points the HMI's config
loader at /mnt/app/eso/hmi/lsd (-Dipl.config.dir.hmi_startup), where a stock
unit has no hmi_startup.json, so the copy inside lsd.jxe is used. When the
setting is on, our lsd.sh points it at the folder with this file instead; an
unreadable or broken file makes the loader fall back to the copy in lsd.jxe.

The move is byte-exact: the TerminalMode item's own bytes are taken out and put
back after Search's; every other byte of the stock file stays where it was.
Nothing here is firmware: the stock file comes from the unit's own lsd.jxe
(resources/hmi_startup.json), pinned per profile outside the repository.

Usage: startup_order.py STOCK.json OUT.json
"""
import json
import re
import sys

HEAD = b'      "name": "LastmodeOrder",\r\n      "components": [\r\n'
TAIL = b"\r\n      ]\r\n"
ITEM = re.compile(rb'        \{\r\n          "name": "([A-Za-z0-9]+)"\r\n {8,40}\}')
MOVED, AFTER, BEFORE = b"TerminalMode", b"Search", b"Navi"


def order(data):
    """The LastmodeOrder names, in order."""
    start, items, _ = split(data)
    return [ITEM.fullmatch(item).group(1).decode() for item in items]


def split(data):
    if data.count(HEAD) != 1:
        raise ValueError("hmi_startup.json: LastmodeOrder not found once.")
    start = data.index(HEAD) + len(HEAD)
    end = data.index(TAIL, start)
    body = data[start:end]
    items = body.split(b",\r\n")
    if any(not ITEM.fullmatch(item) for item in items):
        raise ValueError("hmi_startup.json: an unexpected LastmodeOrder item.")
    if b",\r\n".join(items) != body:
        raise ValueError("hmi_startup.json: LastmodeOrder does not split back.")
    return start, items, end


def move(data):
    """The stock file with TerminalMode moved to right after Search."""
    start, items, end = split(data)
    names = [ITEM.fullmatch(item).group(1) for item in items]
    for name in (MOVED, AFTER, BEFORE):
        if names.count(name) != 1:
            raise ValueError(f"hmi_startup.json: LastmodeOrder has {name.decode()} {names.count(name)} times.")
    if names.index(BEFORE) != names.index(AFTER) + 1:
        raise ValueError("hmi_startup.json: Search is not right before Navi.")
    if names.index(MOVED) < names.index(BEFORE):
        raise ValueError("hmi_startup.json: TerminalMode already starts before Navi.")
    item = items.pop(names.index(MOVED))
    items.insert(names.index(AFTER) + 1, item)
    new = data[:start] + b",\r\n".join(items) + data[end:]
    check(data, new)
    return new


def check(stock, new):
    """new is stock with only TerminalMode moved to right after Search."""
    if len(new) != len(stock):
        raise ValueError("hmi_startup.json: the moved file changed size.")
    a, b = json.loads(stock.decode("utf-8")), json.loads(new.decode("utf-8"))
    before, after = order(stock), order(new)
    want = [n for n in before if n != MOVED.decode()]
    want.insert(want.index(AFTER.decode()) + 1, MOVED.decode())
    if after != want:
        raise ValueError(f"hmi_startup.json: unexpected order {after}.")
    for doc in (a, b):
        lists = [c for c in doc["components"] if c.get("name") == "LastmodeOrder"]
        if len(lists) != 1:
            raise ValueError("hmi_startup.json: LastmodeOrder not parsed once.")
        lists[0]["components"] = sorted(lists[0]["components"], key=lambda c: c["name"])
    if a != b:
        raise ValueError("hmi_startup.json: something besides the LastmodeOrder order changed.")


def main(argv):
    if len(argv) != 3:
        print(__doc__.strip().splitlines()[-1], file=sys.stderr)
        return 2
    with open(argv[1], "rb") as f:
        stock = f.read()
    new = move(stock)
    with open(argv[2], "wb") as f:
        f.write(new)
    print(" ".join(order(new)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
