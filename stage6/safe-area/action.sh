#!/bin/sh
# Calibration preferences only; never changes renderer dimensions or binaries.
set -efu
here=$(CDPATH= cd "$(dirname "$0")" && pwd)
prefix=${PCM4_STAGE6_ROOT-}
if [ "$(uname -s)" = QNX ]; then
    [ -z "$prefix" ] && [ ! -f /usr/apps/MIBRoot ] || exit 2
else
    [ "${PCM4_STAGE6_TEST-}" = 1 ] && [ -n "$prefix" ] || exit 2
fi
app=$prefix/mnt/app/root/pcm4-projection
fail() { echo "$*" >&2; exit 2; }
show() {
    echo 'Saved for the next CarPlay connection:'
    if [ -f "$app/safe-area.conf" ]; then cat "$app/safe-area.conf";else echo 'Absent: compiled default (104,44), 240x360';fi
    echo 'Last advertised geometry (diagnostic record, not proof the process is still running):'
    if [ -f "$prefix/tmp/pcm4-safe-area-active" ]; then cat "$prefix/tmp/pcm4-safe-area-active";else echo 'No record from the configurable hook yet';fi
}
case "${1-}" in
  stage6-safe-status) show;exit 0 ;;
  stage6-safe-square) x=74;y=74;w=300;h=300 ;;
  stage6-safe-default|stage6-safe-tall) x=104;y=44;w=240;h=360 ;;
  stage6-safe-custom)
    file=$here/custom.conf
    [ -f "$file" ] || fail 'Missing SD stage6/safe-area/custom.conf'
    size=$(wc -c < "$file")
    [ "$size" -lt 96 ] || fail 'Custom config too long'
    [ "$(sed -n '1p' "$file")" = PCM4SAFE1 ] && [ "$(sed -n '3p' "$file")" = END1 ] || fail 'Invalid custom config framing'
    [ -z "$(sed -n '4,$p' "$file")" ] || fail 'Unexpected custom config content'
    line=$(sed -n '2p' "$file");set -- $line
    [ "$#" = 4 ] || fail 'Expected four integers: X Y WIDTH HEIGHT'
    x=$1;y=$2;w=$3;h=$4 ;;
  *) fail 'Unknown safe-area action' ;;
esac
for value in "$x" "$y" "$w" "$h"; do
    case "$value" in ''|*[!0-9]*) fail 'Coordinates must be unsigned decimal integers' ;; esac
    [ "${#value}" -le 3 ] || fail 'Coordinate too long'
    # Avoid shell octal interpretation, and keep native/shell parsing consistent.
    case "$value" in 0) ;; 0*) fail 'Use decimal values without leading zeros' ;; esac
done
[ "$w" -gt 0 ] && [ "$h" -gt 0 ] && [ $((x+w)) -le 448 ] && [ $((y+h)) -le 448 ] || fail 'Rectangle outside 448x448 canvas'
for px in "$x" "$((x+w))"; do
    for py in "$y" "$((y+h))"; do
        dx=$((2*px-448));dy=$((2*py-448))
        [ $((dx*dx+dy*dy)) -le 200704 ] || fail 'Rectangle corner outside assumed circular aperture'
    done
done
pending=$app/safe-area.conf.new-$$
cleanup() {
    rm -f "$pending"
    if [ -z "$prefix" ]; then sync && mount -ur /mnt/app || exit 2;fi
}
[ -d "$app" ] || fail 'Projection installation folder missing'
if [ -z "$prefix" ]; then mount -uw /mnt/app || exit 2;fi
trap cleanup EXIT
[ ! -e "$pending" ] || fail 'Staging file exists'
{ echo PCM4SAFE1;echo "$x $y $w $h";echo END1; } > "$pending"
chmod 644 "$pending"
mv -f "$pending" "$app/safe-area.conf"
echo "Saved ($x,$y), ${w}x${h}. Configurable Stage6/7 hook required."
echo 'Disconnect and reconnect CarPlay to apply. Existing session geometry stays fixed.'
show
