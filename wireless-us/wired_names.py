#!/usr/bin/env python3
"""0.7.0: neutral names for the wired installer tree and its HMI classes.

The pinned base cards and the wired add-on jars were built with development
names (pcm4-tests/, stage6, stage7, Stage6Settings, Stage7Page). This module is
the one mapping to the names a 0.7.0 card and unit carry:

    pcm4-tests/stage6/       -> pcm4ac-kit/wired/        (installer scripts)
    pcm4-tests/stage7/full/  -> pcm4ac-kit/wired/full/   (the installed package)
    pcm4-tests/stage6/full/  -> dropped (the package without the settings page;
                                no menu item installed it since 0.6.1)
    pcm4-tests/...           -> pcm4ac-kit/...

Command line, for build-region-hmi.sh:
    wired_names.py jar IN OUT      rename classes and strings of an add-on jar
    wired_names.py source IN OUT   the same mapping on a Java source
"""
from io import BytesIO
from pathlib import Path
import re
import struct
import sys
from zipfile import ZipFile

OLD_KIT, KIT = "pcm4-tests/", "pcm4ac-kit/"
WIRED = KIT + "wired/"
FULL = WIRED + "full/"
OLD_NAME = re.compile(rb"(?i)stage[ _-]?[67]|pcm4-tests")

# HMI classes and strings (longest first where one contains another).
JAVA = (
    ("PCM4Stage6Flush", "Pcm4acFlush"),
    ("Stage6Settings", "Pcm4acSettings"),
    ("Stage6Probe", "Pcm4acStorageProbe"),
    ("Stage7Probe", "Pcm4acScreenProbe"),
    ("Stage7Page", "Pcm4acPage"),
    ("PCM4_STAGE6_DB_PATCH", "PCM4AC_DB_PATCH"),
    ("PCM4_STAGE7_PATCH", "PCM4AC_PAGE_PATCH"),
    ("stage6-db-enabled", "settings-enabled"),
    ("stage7-page-enabled", "page-enabled"),
    ("pcm4-stage7-", "pcm4ac-page-"),
    ("PCM4-stage7-", "pcm4ac-page-"),
    ("PCM4-stage6-db", "pcm4ac-settings-db"),
    ("Stage6 storage", "Settings storage"),
    ("Stage7 page", "Settings page"),
)

# Wired installer scripts, applied in order.
SHELL = (
    # complete.sh and action.sh: one package, one install and one restore action.
    ("  stage6-install-all) full=$here/full;page=off;;\n  stage7-install-all) full=$base/stage7/full;page=add;;",
     "  wired-install) full=$here/full;page=add;;"),
    ("stage6-install-all|stage7-install-all|stage6-revert-stock|stage7-revert-stock", "wired-install|wired-restore"),
    ("stage6-revert-stock|stage7-revert-stock", "wired-restore"),
    ('echo "${1%%-install-all}" > "$app/complete-install"', 'echo wired > "$app/complete-install"'),
    ("stage6-status|stage7-status", "wired-status"),
    ("stage6-|stage7-)", "wired-)"),
    ("stage6-*|stage7-*", "wired-*"),
    ("stage6|stage7)", "wired)"),
    ("$base/$mode/full", "$base/wired/full"),
    # An older card's receipts, when its files are still on this SD card.
    ("    else fail 'No verified stock-backup receipt; originals will not be guessed';fi\n",
     "    elif [ -f \"$old_state/complete-backup-path\" ]; then backup=$(cat \"$old_state/complete-backup-path\")\n"
     "    elif [ -f \"$old_state/pending-backup-path\" ]; then backup=$(cat \"$old_state/pending-backup-path\")\n"
     "    else fail 'No verified stock-backup receipt; originals will not be guessed';fi\n"),
    ("registry=$here/known-variants.manifest\n",
     "registry=$here/known-variants.manifest\n"
     "old_state=${base%/*}/pcm4-tests/state   # receipts of a card before 0.7.0\n"),
    ("PCM4_STAGE6_", "PCM4_WIRED_"),
    ("stage6-db-enabled", "settings-enabled"),
    ("stage7-page-enabled", "page-enabled"),
    ("pcm4-stage7-health", "pcm4ac-page-health"),
    ("PCM4-stage7-health", "pcm4ac-page-health"),
    ("Active Stage6/7 release actions", "Active wired CarPlay actions"),
    ("current Stage6/7 action", "wired action"),
    ("Complete Stage6/7 install", "Complete wired install"),
    ("Configurable Stage6/7 hook", "Configurable hook"),
    ("Separate Stage6 entry point; the Stage5 launcher/dispatcher are unchanged.", "Wired CarPlay entry point."),
    ("Stage6 DB / Stage7 CAR page candidate.", "Wired CarPlay action."),
    ("Stage6 Java worker", "Settings service"),
    ("Stage6 health", "Settings health"),
    ("shared by the two current stages", "for wired CarPlay"),
    ("Stage6/7", "wired CarPlay"),
    ("Stage6 ", "Wired "),
    ("Stage7 ", "Wired "),
    ("stage6/", "wired/"),
    ("stage7/", "wired/"),
    ("stage6-", "wired-"),
    ("stage7-", "wired-"),
    ("pcm4-tests", "pcm4ac-kit"),
)
# The one legacy path the card keeps (complete.sh old_state, above).
KEPT = b"old_state=${base%/*}/pcm4-tests/state   # receipts of a card before 0.7.0\n"


def java_text(text):
    for old, new in JAVA:
        text = text.replace(old, new)
    return text


def shell_text(text):
    kept = KEPT.decode()
    out = text
    for old, new in SHELL[:-1]:
        out = out.replace(old, new)
    old, new = SHELL[-1]
    return kept.join(part.replace(old, new) for part in out.split(kept))


def _constants(data):
    """(tag, start, end) of every constant pool entry of a class file."""
    count, at, index = struct.unpack(">H", data[8:10])[0], 10, 1
    while index < count:
        tag = data[at]
        if tag == 1:
            size = 3 + struct.unpack(">H", data[at + 1:at + 3])[0]
        else:
            size = {3: 5, 4: 5, 5: 9, 6: 9, 7: 3, 8: 3, 9: 5, 10: 5, 11: 5, 12: 5,
                    15: 4, 16: 3, 17: 5, 18: 5, 19: 3, 20: 3}[tag]
        yield tag, at, at + size
        at += size
        index += 2 if tag in (5, 6) else 1


def class_names(data):
    """Rename inside UTF-8 constants. Everything else refers to them by index,
    so no other byte of the class file changes."""
    if data[:4] != b"\xca\xfe\xba\xbe":
        raise ValueError("not a class file")
    out, end = [data[:10]], 10
    for tag, start, end in _constants(data):
        entry = data[start:end]
        if tag == 1:
            text = entry[3:]
            for old, new in JAVA:
                text = text.replace(old.encode(), new.encode())
            entry = b"\x01" + struct.pack(">H", len(text)) + text
        out.append(entry)
    return b"".join(out) + data[end:]


def jar_names(data):
    """The jar with renamed classes; entry order, times and modes are kept."""
    target = BytesIO()
    with ZipFile(BytesIO(data)) as source, ZipFile(target, "w") as built:
        for info in source.infolist():
            body = source.read(info)
            if info.filename.endswith(".class"):
                body = class_names(body)
            info.filename = java_text(info.filename)
            built.writestr(info, body)
    return target.getvalue()


def rename_tree(files):
    """Give a base card's wired tree its 0.7.0 names (files: name -> (data, mode))."""
    for name in list(files):
        # COMPLETE_INSTALL.md describes GEM screens the card lost in 0.6.1.
        if name.startswith(OLD_KIT + "stage6/full/") or name == OLD_KIT + "stage6/COMPLETE_INSTALL.md":
            del files[name]
    for name in [n for n in files if n.startswith(OLD_KIT)]:
        data, mode = files.pop(name)
        rel = name[len(OLD_KIT):]
        if rel.startswith("stage7/full/"):
            new = FULL + rel[len("stage7/full/"):]
        elif rel.startswith("stage6/"):
            new = WIRED + rel[len("stage6/"):]
        else:
            new = KIT + rel
        if new in files:
            raise ValueError(f"{name}: {new} exists already")
        if rel == "sdprobe.exe":
            # Compiled-in "%s/pcm4-tests" (native/pcm4_sd_probe.c); same length.
            if data.count(b"%s/pcm4-tests\0") != 1 or len(OLD_KIT) != len(KIT):
                raise ValueError("sdprobe.exe: unexpected probe folder")
            data = data.replace(b"%s/pcm4-tests\0", b"%s/pcm4ac-kit\0")
        elif rel.endswith((".sh", ".md")):
            data = shell_text(data.decode()).encode()
        files[new] = (data, mode)


def old_names(name, data):
    """Old names left in one card file (gate_names)."""
    found = {m.decode() for m in OLD_NAME.findall(name.encode())}
    if name.endswith(".jar"):
        with ZipFile(BytesIO(data)) as jar:
            for entry in jar.namelist():
                found |= {f"{entry}: {m.decode()}" for m in OLD_NAME.findall(entry.encode() + b"\n" + jar.read(entry))}
        return found
    if data[:4] == b"\x7fELF":
        # The Opus codec's own symbols (silk_CB_lags_stage2 ...) are not ours: 2 and 3 only.
        return found | {m.decode() for m in OLD_NAME.findall(data)}
    return found | {m.decode() for m in OLD_NAME.findall(data.replace(KEPT, b""))}


def gate_names(files):
    """No development name of the wired tree may be left on a card."""
    left = {name: sorted(hits) for name, (data, _) in files.items() if (hits := old_names(name, data))}
    if left:
        raise ValueError(f"Old development names left on the card: {left}")


if __name__ == "__main__":
    kind, source, target = sys.argv[1:]
    body = Path(source).read_bytes()
    Path(target).write_bytes(jar_names(body) if kind == "jar" else java_text(body.decode()).encode())
