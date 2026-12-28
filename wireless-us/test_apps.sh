#!/bin/sh
# Host test for pcm4ac-apps.sh (0.8.0 app framework, root side) and its keeper
# hook in pcm4ac-iap2-align.sh. Runs the real scripts under a fake root.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
t=$(mktemp -d)
trap 'rm -rf "$t"' 0
fail() { echo "FAIL: $*"; [ ! -f "$t/out.log" ] || sed 's/^/  | /' "$t/out.log"; exit 1; }
r=$t/r
apps=$r/mnt/persist/pcm4-apps
export PCM4_WIRELESS_ROOT_PREFIX=$r

setup() {
    rm -rf "$r" "$t/card"
    mkdir -p "$r/mnt/app/root/pcm4-wireless" "$r/mnt/persist/pcm4-wireless" "$r/ramdisk/var/run/pcm4-wireless" \
             "$r/tmp" "$r/fs/sda0" "$t/card/apps/demo" "$t/card/apps/second"
    cp "$here/pcm4ac-apps.sh" "$t/card/pcm4ac-apps.sh"
    printf 'PK\003\004demo jar 1\n' > "$t/card/apps/demo/app.jar"
    printf 'id=demo\nname=Demo\nversion=1.0.0\napi=1\ntype=java\nentry=x.Demo\n' > "$t/card/apps/demo/app.properties"
    printf 'PK\003\004second jar\n' > "$t/card/apps/second/app.jar"
    printf 'id=second\nname=Second\nversion=2.0.0\napi=1\ntype=java\nentry=x.Second\n' > "$t/card/apps/second/app.properties"
    listing
    : > "$t/out.log"
}
listing() {
    (cd "$t/card/apps" && shasum -a 256 demo/app.jar demo/app.properties second/app.jar second/app.properties > apps.sha256)
}
run() { sh "$t/card/pcm4ac-apps.sh" "$@" >> "$t/out.log" 2>&1; }
sum() { set -- $(shasum -a 256 "$1"); echo "$1"; }
conf() { awk -v k="$2=" 'index($0, k) == 1 { v = substr($0, length(k) + 1) } END { print v }' "$1"; }
request() { cat > "$r/tmp/pcm4ac-apps-request"; }

# --- the unit shell's limits ---
for f in pcm4ac-apps.sh; do
    grep -v '^ *#' "$here/$f" | grep -En '\b(cmp|date|hexdump|od|printf|rmdir|tr|xxd)\b' && fail "$f uses a command the unit lacks"
    grep -En '^(stop|type|r|history|hash|functions|integer|nohup|suspend|autoload|local)\(\)' "$here/$f" && fail "$f defines a ksh alias name"
done

# --- install ---
setup
run status
grep -q 'No apps installed' "$t/out.log" || fail "status without apps"
grep -q 'This card carries 2 apps' "$t/out.log" || fail "status counts card apps"
run install || fail "install"
[ -f "$apps/demo/app.jar" ] && [ -f "$apps/second/app.properties" ] || fail "installed folders"
grep -q "^$(sum "$t/card/apps/demo/app.jar") demo\$" "$apps/allowed.list" || fail "allow list demo"
grep -q "^$(sum "$t/card/apps/second/app.jar") second\$" "$apps/allowed.list" || fail "allow list second"
[ "$(wc -l < "$apps/allowed.list" | awk '{ print $1 }')" = 2 ] || fail "allow list rows"
[ ! -d "$apps/demo.new" ] && [ ! -d "$apps/demo.old" ] || fail "no staging left"
grep -q 'installed: demo (off' "$t/out.log" || fail "install text"
[ ! -f "$apps/state/demo.conf" ] || fail "apps start off (no state)"

# --- update keeps state and data; the old hash leaves the list ---
mkdir -p "$apps/state" "$r/mnt/persist/pcm4-apps-data/demo"
echo 'enabled=1' > "$apps/state/demo.conf"; echo 'stored' > "$r/mnt/persist/pcm4-apps-data/demo/notes"
old=$(sum "$t/card/apps/demo/app.jar")
printf 'PK\003\004demo jar 2\n' > "$t/card/apps/demo/app.jar"; listing
: > "$t/out.log"; run install || fail "update"
grep -q 'updated: demo' "$t/out.log" || fail "update text"
grep -q "$old" "$apps/allowed.list" && fail "old hash still allowed"
grep -q "^$(sum "$t/card/apps/demo/app.jar") demo\$" "$apps/allowed.list" || fail "new hash allowed"
[ "$(conf "$apps/state/demo.conf" enabled)" = 1 ] && [ -f "$r/mnt/persist/pcm4-apps-data/demo/notes" ] || fail "update kept state and data"

# --- refusals change nothing ---
cp -R "$apps" "$t/before"
printf 'PK\003\004tampered\n' > "$t/card/apps/second/app.jar"
: > "$t/out.log"; run install && fail "tampered jar installed"
grep -q 'REFUSED: second/app.jar does not match' "$t/out.log" || fail "tamper text"
diff -r "$t/before" "$apps" >/dev/null || fail "refusal changed the unit"
listing; mkdir "$t/card/apps/Bad"; cp "$t/card/apps/demo/app.jar" "$t/card/apps/Bad/app.jar"
(cd "$t/card/apps" && shasum -a 256 Bad/app.jar >> apps.sha256)
: > "$t/out.log"; run install && fail "bad id installed"
grep -q 'REFUSED: bad app folder name' "$t/out.log" || fail "bad id text"
rm -rf "$t/card/apps/Bad"; listing
head -c 600000 /dev/zero > "$t/card/apps/second/app.jar"; listing
: > "$t/out.log"; run install && fail "big jar installed"
grep -q 'REFUSED: second is too big' "$t/out.log" || fail "big jar text"
diff -r "$t/before" "$apps" >/dev/null || fail "refusals changed the unit"
rm -rf "$t/before"

# --- remove.list on the card ---
printf 'PK\003\004second jar\n' > "$t/card/apps/second/app.jar"; listing
mkdir -p "$apps/gone"; echo 'id=gone' > "$apps/gone/app.properties"; echo "$(sum "$apps/gone/app.properties") gone" >> "$apps/allowed.list"
echo 'gone' > "$t/card/apps/remove.list"
: > "$t/out.log"; run install || fail "install with remove.list"
[ ! -d "$apps/gone" ] && ! grep -q ' gone$' "$apps/allowed.list" || fail "remove.list removed gone"
grep -q 'removed: gone' "$t/out.log" || fail "remove text"
rm -f "$t/card/apps/remove.list"

# --- keeper: requests ---
mkdir -p "$r/tmp/pcm4ac-apps-data/demo"
echo 'hello' > "$r/tmp/pcm4ac-apps-data/demo/greeting"
request <<'EOF'
enabled demo 1
set demo units imperial
open demo 1000
put demo greeting 1
fails second 1
enabled nothere 1
end
EOF
: > "$t/out.log"; run keep || fail "keep"
[ "$(conf "$apps/state/demo.conf" enabled)" = 1 ] && [ "$(conf "$apps/state/demo.settings" units)" = imperial ] || fail "enabled/set applied"
[ "$(cat "$apps/state/demo.open")" = 1000 ] || fail "open marker"
[ "$(cat "$r/mnt/persist/pcm4-apps-data/demo/greeting")" = hello ] || fail "put copied"
[ "$(conf "$apps/state/second.conf" fails)" = 1 ] || fail "fails applied"
[ ! -e "$apps/state/nothere.conf" ] && [ ! -d "$apps/nothere" ] || fail "uninstalled id ignored"
grep -q 'request applied' "$t/out.log" || fail "keeper log"
grep -Eq 'demo|second|imperial|hello' "$t/out.log" && fail "keeper log carries names or values"
# Unchanged file: nothing done (data changed in RAM is not copied without a new put line).
echo 'later' > "$r/tmp/pcm4ac-apps-data/demo/greeting"
: > "$t/out.log"; run keep
[ ! -s "$t/out.log" ] && [ "$(cat "$r/mnt/persist/pcm4-apps-data/demo/greeting")" = hello ] || fail "unchanged request reapplied"
request <<'EOF'
enabled demo 0 throw
set demo units imperial
settled demo 1030
put demo greeting 2
del demo notes
end
EOF
run keep
[ "$(conf "$apps/state/demo.conf" enabled)" = 0 ] && [ "$(conf "$apps/state/demo.conf" why)" = throw ] || fail "disable with why"
[ "$(cat "$r/mnt/persist/pcm4-apps-data/demo/greeting")" = later ] || fail "second put copied"
[ ! -e "$r/mnt/persist/pcm4-apps-data/demo/notes" ] && [ -f "$apps/state/demo.settled" ] || fail "del and settled"
request <<'EOF'
closed demo
end
EOF
run keep
[ ! -e "$apps/state/demo.open" ] && [ ! -e "$apps/state/demo.settled" ] || fail "closed clears markers"
# Re-enabling resets fails.
echo 'fails=2' >> "$apps/state/demo.conf"
request <<'EOF'
enabled demo 1
end
EOF
run keep
[ "$(conf "$apps/state/demo.conf" fails)" = 0 ] && [ "$(conf "$apps/state/demo.conf" why)" = "" ] || fail "enable resets fails and why"
# Bad files are ignored whole.
cp "$apps/state/demo.conf" "$t/conf.before"
for body in 'enabled demo 0\nset demo k a/b\nend' 'enabled demo 0' 'enabled demo 0\nrm -rf /\nend' 'enabled ../x 0\nend' \
            'put demo ../x 3\nend' 'set demo key va;lue\nend' 'enabled demo 2\nend'; do
    printf "$body\n" | request
    run keep
    diff "$t/conf.before" "$apps/state/demo.conf" >/dev/null || fail "bad request applied: $body"
done
# Symlinked data source is refused.
ln -s /etc/passwd "$r/tmp/pcm4ac-apps-data/demo/link"
printf 'put demo link 9\nend\n' | request; run keep
[ ! -e "$r/mnt/persist/pcm4-apps-data/demo/link" ] || fail "symlink copied"
# Storage limit (16 files).
i=0; while [ $i -lt 15 ]; do echo x > "$r/mnt/persist/pcm4-apps-data/demo/f$i"; i=$((i + 1)); done
echo y > "$r/tmp/pcm4ac-apps-data/demo/extra"
printf 'put demo extra 10\nend\n' | request; run keep
[ ! -e "$r/mnt/persist/pcm4-apps-data/demo/extra" ] || fail "seventeenth file copied"

# --- boot: crash marker, SD kill switch ---
echo 5000 > "$apps/state/demo.open"
echo 6000 > "$apps/state/second.open"; echo 6030 > "$apps/state/second.settled"
: > "$t/out.log"; run boot
[ "$(conf "$apps/state/demo.conf" enabled)" = 0 ] && [ "$(conf "$apps/state/demo.conf" why)" = crash ] || fail "crash marker switches off"
[ "$(conf "$apps/state/second.conf" enabled)" != 0 ] || [ "$(conf "$apps/state/second.conf" why)" != crash ] || fail "settled app kept"
[ ! -e "$apps/state/demo.open" ] && [ ! -e "$apps/state/second.open" ] && [ ! -e "$apps/state/second.settled" ] || fail "markers cleared"
[ ! -e "$r/tmp/pcm4ac-apps-off" ] || fail "kill switch without card file"
: > "$r/fs/sda0/pcm4-apps-off.txt"; run boot
[ -f "$r/tmp/pcm4ac-apps-off" ] || fail "SD kill switch"

# --- keeper hook in pcm4ac-iap2-align.sh ---
rm -f "$r/tmp/pcm4ac-apps-off" "$r/ramdisk/var/run/pcm4-wireless/apps-request.last"
cp "$t/card/pcm4ac-apps.sh" "$r/mnt/app/root/pcm4-wireless/pcm4ac-apps.sh"
echo 7000 > "$apps/state/demo.open"; echo 'enabled=1' > "$apps/state/demo.conf"
printf 'set demo units metric\nend\n' | request
: > "$t/out.log"
PCM4_KEEPER_ONCE=1 sh "$here/pcm4ac-iap2-align.sh" keep >> "$t/out.log" 2>&1 || fail "align keep"
[ "$(conf "$apps/state/demo.settings" units)" = metric ] || fail "keeper applied the request"
[ "$(conf "$apps/state/demo.conf" why)" = crash ] || fail "keeper ran the boot step"
[ -f "$r/tmp/pcm4ac-apps-off" ] || fail "keeper SD kill switch"

# --- off / on / remove / restore wipe ---
run off; [ -f "$apps/off" ] || fail "off"
run on; [ ! -f "$apps/off" ] || fail "on"
run remove || fail "remove"
[ ! -e "$apps" ] && [ ! -e "$r/mnt/persist/pcm4-apps-data" ] || fail "remove all"
grep -q 'rm -rf "\$dir"' "$here/carplay.sh" && grep -q 'persist/pcm4-apps-data' "$here/carplay.sh" || fail "restore wipes the apps"
grep -q 'apps-status|apps-install|apps-off|apps-on|apps-remove' "$here/entry.sh" "$here/region-select.sh" || fail "actions routed"
run bogus && fail "unknown action accepted"

echo "test_apps: install/update/refusals/remove.list, allow list, keeper requests (all verbs, bad files, symlink, storage limit), boot crash marker, SD kill switch, align keeper hook, off/on/remove PASS"
