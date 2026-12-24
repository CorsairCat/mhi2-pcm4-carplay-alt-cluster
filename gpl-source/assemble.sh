#!/bin/sh
# assemble.sh WORKDIR: rebuild the full source trees of the shipped wireless
# components. Takes a checkout of luka-dev/mib2q-carplay-rgi at a76f469 (GPL-3.0)
# and lays this folder's changed and new files on top.
#   WORKDIR/hook-tree    upstream + hook/                 (libcarplay_hook.so)
#   WORKDIR/daemon-tree  upstream + daemon/ in wireless/daemon
#   WORKDIR/si-tree      upstream + si-adapter/ in wireless/si
set -eu
[ $# -eq 1 ] || { echo "usage: $0 WORKDIR" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1"; work=$(cd "$1" && pwd)
rev=a76f46935a3047b9b3c1928cd58731a80218fbf7
up=$work/upstream
if [ ! -d "$up/.git" ]; then
    git clone --quiet https://github.com/luka-dev/mib2q-carplay-rgi.git "$up"
fi
git -C "$up" -c advice.detachedHead=false checkout --quiet "$rev"

tree() { # NAME SUBDIR OVERLAY
    rm -rf "$work/$1"
    # A git checkout, not an archive: the hook's build ID embeds the revision
    # (a76f469-dirty in the shipped build).
    git clone --quiet --no-checkout "$up" "$work/$1"
    git -C "$work/$1" -c advice.detachedHead=false checkout --quiet "$rev"
    (cd "$here/$3" && tar -cf - .) | (cd "$work/$1/$2" && tar -xf -)
    echo "$work/$1"
}
tree hook-tree . hook
tree daemon-tree wireless/daemon daemon
tree si-tree wireless/si si-adapter
