"""Explicit local developer build. The upstream release workflow never imports this module."""

import argparse
import os
import subprocess
import sys
from pathlib import Path

from stage import JP, PROF, A, D, K, P, S, W, digest, one, require, sha, stage, sums

sys.path.insert(0, str(A / "wireless-us"))
from card_zip import checked_card, write_card

BASE_SHA256 = "c4a5ff37b03468364b816e3251e6b1b977872055fe79730761f39f0c3aaed1f5"
SELECT = "pcm4-select/"
SELECTOR = SELECT + "select.sh"
INSTALL = "experimental-universal.zip"
RESTORE = "jp1102-manual-restore.zip"


def profiles(card):
    return sorted(
        n.rsplit("/", 1)[0] + "/" for n in card if n.startswith(PROF) and n.endswith("/overlay.sha256")
    )


def region_files(card, profile):
    prefix = profile + "files/"
    return {n[len(prefix) :]: v for n, v in card.items() if n.startswith(prefix)}


def view(card, profile):
    common = {n: v for n, v in card.items() if n.startswith((W, K))}
    return common | region_files(card, profile)


def index(card, profile):
    files = region_files(card, profile)
    card[profile + "overlay.sha256"] = "".join(
        f"{sha(data)} {name}\n" for name, data in sorted(files.items())
    ).encode()


def check_views(before, after, jp, recovery):
    require(profiles(after) == ([JP] if recovery else sorted(profiles(before) + [JP])), "profile list")
    for profile in profiles(after):
        actual = view(after, profile)
        expected = jp if profile == JP else view(before, profile)
        require(actual == expected, "changed materialized payload " + profile)
        require(actual[W + "identity.manifest"] == after[profile + "identity.manifest"], "identity")
        rows = after[profile + "overlay.sha256"].decode().splitlines()
        files = region_files(after, profile)
        require(
            len(rows) == len(files) and set(rows) == {sha(data) + " " + n for n, data in files.items()},
            "overlay rows",
        )


def guard(card, recovery):
    # Restrict the new target only. The MMX selector validates the profile
    # and allowed action before placing any files or authorizing RCC handoff.
    actions = ["check/check", "wireless/carplay-status", "wireless/status", "wireless/carplay-restore"]
    if not recovery:
        actions += ["wireless/backup", "wireless/carplay-install"]
    common = [n for n in card if n.startswith((K, W))]
    card[SELECT + "jp-common.sha256"] = sums(card, common)
    script = card[SELECTOR]
    guard = b""
    for path in (
        JP + "identity.manifest",
        JP + "overlay.sha256",
        SELECT + "jp-common.sha256",
        SELECT + "identity-check.sh",
    ):
        rel = path[len(SELECT) :]
        guard += (
            f'[ "$(ident_hash "$here/{rel}")" = "{sha(card[path])}" ] || '
            f'{{ echo "REFUSED: damaged {rel}"; exit 2; }}\n'
        ).encode()
    script = one(script, b"matched=\n", guard + b"matched=\n")
    policy = b"""if [ "$matched" = jp1102 ]; then
    case "$kind/$action" in
        @JP_ACTIONS@) ;;
        *) refuse_files "Action not supported on this JP card." ;;
    esac
    if [ "$action" = carplay-install ]; then
        [ ! -e "$sd/pcm4-restore.txt" ] && [ ! -L "$sd/pcm4-restore.txt" ] ||
            refuse_files "Remove the conflicting restore request."
    fi
    while read -r digest rel extra; do
        [ -z "$extra" ] && [ "${#digest}" -eq 64 ] || refuse_files "Invalid common file row."
        case "$rel" in *..*|*[!a-zA-Z0-9_./-]*) refuse_files "Invalid common file path." ;; esac
        case "$rel" in pcm4ac-kit/*|pcm4-wireless/*) ;; *) refuse_files "Unexpected file path." ;; esac
        actual=$(ident_hash "$sd/$rel") || actual=
        [ "$actual" = "$digest" ] || refuse_files "Common file damaged."
    done < "$here/jp-common.sha256"
fi
"""
    card[SELECTOR] = one(
        script,
        b"placed=0\n",
        policy.replace(b"@JP_ACTIONS@", "|".join(actions).encode()) + b"placed=0\n",
    )
    subprocess.run(["sh", "-n"], input=card[SELECTOR], check=True)


def recovery_menu(card):
    # Deliberately manual. No marker that can request an automatic restore
    # before the JP selector has even checked the unit.
    for name in list(card):
        if name.startswith("esd/"):
            del card[name]
    lines = [
        "screen PCM4_JP main",
        "",
        "keyValue",
        "    value String sys 0x00000000 0",
        '    label "JP MU1102 manual recovery"',
        "    poll 0",
        "",
    ]
    for title, action in [
        ("Verify firmware", "check"),
        ("Installed version", "carplay-status"),
        ("Restore stock CarPlay files", "carplay-restore"),
    ]:
        name = "esd/scripts/pcm4-" + action + ".sh"
        cmd = action if action == "check" else "wireless " + action
        card[name] = (
            '#!/bin/sh\nexec /bin/sh "/net/mmx/fs/sda0/pcm4-select/select.sh" ' + cmd + "\n"
        ).encode()
        lines += [
            "script",
            f'    value sys 1 0x0100 "/net/mmx/fs/sda0/{name}"',
            f'    label "{title}"',
            "",
        ]
    card["esd/Launcher-sda0.esd"] = "\r\n".join(lines).encode()


def assemble(base, jp, recovery=False):
    original = profiles(base)
    require(len(original) == 9 and JP not in original, "unexpected universal base")
    card = dict(base)
    card.pop("pcm4-log.txt", None)
    if recovery:
        for name in list(card):
            if name.startswith(PROF):
                del card[name]
        recovery_menu(card)
    # A modified shared file must become an overlay in *every* profile.
    # Otherwise selecting JP once could poison an existing profile later.
    for name in list(base):
        if name.startswith((W, K)) and base[name] != jp.get(name):
            del card[name]
            if not recovery:
                for profile in original:
                    card.setdefault(profile + "files/" + name, base[name])
    for name, data in jp.items():
        if name not in card:
            card[JP + "files/" + name] = data
    card[JP + "profile.conf"] = b"label=JP MHI2_JP_POG24_P1102 MU1102 HW055\n"
    card[JP + "identity.manifest"] = jp[W + "identity.manifest"]
    card[JP + "README.md"] = (S / "README.md").read_bytes()
    card[JP + "README-INSTALL.md"] = card[JP + "README.md"]
    card["README-INSTALL.md"] = card[JP + "README.md"]
    if recovery:
        card["README.md"] = card[JP + "README.md"]
    for profile in ([] if recovery else original) + [JP]:
        index(card, profile)
    guard(card, recovery)
    check_views(base, card, jp, recovery)
    return card


def load_base(path):
    require(digest(path) == BASE_SHA256, "Only the verified universal v0.8.4-rc2 ZIP is supported")
    return checked_card(path)


def package(archive):
    before = load_base(archive)
    base = {k: v[0] for k, v in before.items()}
    jp = stage(base)
    out = P / "private/cards"
    out.mkdir(mode=0o700)
    for recovery, name in [(False, INSTALL), (True, RESTORE)]:
        card = assemble(base, jp, recovery)
        files = {}
        for k, v in card.items():
            rel = k.split("/files/", 1)[-1]
            template = before.get(k) or before.get(rel) or before.get(PROF + "mu1394/files/" + rel)
            default = (0o100755 if k.endswith(".sh") else 0o100644) << 16
            files[k] = (v, template[1] if template else default)
        path = out / name
        write_card(files, path)
        check_views(base, {k: v[0] for k, v in checked_card(path).items()}, jp, recovery)
        print(digest(path), name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("universal", type=Path)
    args = parser.parse_args()
    load_base(args.universal)
    os.umask(0o077)
    require(not (P / "private/cards").exists(), "Use a fresh lab")
    require(
        Path(os.environ["JP1102_JXE"]).resolve() == (D / "lsd.jxe").resolve(), "JXE/export mismatch"
    )
    # Keep all outputs, including Java intermediates, outside the repository.
    for script in [S.parent / "build_hmi.py", S / "cross.py", S / "rust_jp.py"]:
        subprocess.run([sys.executable, "-B", script], check=True)
    package(args.universal)


if __name__ == "__main__":
    main()
