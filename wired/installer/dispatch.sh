#!/bin/sh
set -eu
base=/net/mmx/fs/sda0/pcm4-tests
export IPL_CONFIG_DIR=/etc/eso/production
[ "$(uname -s)" = QNX ] || { echo 'QNX required'; exit 2; }
if [ "${1-}" != --mmx ]; then
    if [ -f /usr/apps/MIBRoot ]; then
        exec on -f mmx /bin/sh "$base/stage6/dispatch.sh" --mmx "${1-}"
    fi
    set -- --mmx "$@"
fi
shift
[ ! -f /usr/apps/MIBRoot ] || { echo 'MMX required'; exit 2; }
cd "$base"
mkdir -p logs state
# No new action locks or prior-test prerequisite gates. Run one action at a time.
log=$base/logs/$("$base/pcm4tools.exe" stamp)-$$-${1-}.txt
set +e
/bin/sh "$base/stage6/action.sh" "${1-}" > "$log" 2>&1
result=$?
set -e
echo "${1-} exit=$result log=$log" > state/stage6-last-result
cat "$log"
echo "Saved: $log"
exit "$result"
