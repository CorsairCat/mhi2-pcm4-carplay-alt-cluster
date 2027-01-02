#!/bin/sh
# Builds spatial103.c for a 32-bit host against the test doubles and runs
# every mode. Usage: run.sh <hook tree root> <work dir>
set -e
ROOT=$1; OUT=$2; HERE=$ROOT/tests/spatial103_glue
CF="-m32 -std=gnu99 -O1 -g -Wall -Wextra -Werror -D_GNU_SOURCE -I$ROOT/hook -I$HERE"
cc $CF -shared -fPIC $HERE/stubs.c -o $OUT/libs103stubs.so -lpthread
cc $CF -shared -fPIC $HERE/fakeapac.c -o $OUT/libfakeapac.so
cc $CF -shared -fPIC -DCP103_HOST_TEST -DENABLE_LOGGING=0 $ROOT/hook/wireless/spatial103.c \
    $ROOT/hook/audio/apap_crypto.c $ROOT/hook/audio/apap_lifecycle.c $ROOT/hook/audio/spatial_downmix.c \
    -o $OUT/libs103.so -lpthread -ldl
cc $CF $HERE/glue_test.c -L$OUT -ls103 -ls103stubs -lpthread -ldl -Wl,-rpath,$OUT -o $OUT/s103glue
: > $OUT/switch.on
echo 'spatial_audio=on' > $OUT/region.on
echo 'spatial_audio=off' > $OUT/region.off
run() { # mode switch-file region-file codec-lib
    CP_SPATIAL_SWITCH_FILE=$2 CP_SPATIAL_REGION_CONF=$3 CP_SPATIAL_CODEC_LIB=$4 $OUT/s103glue $1 2>$OUT/$1.err ||
        { echo "FAILED mode $1"; cat $OUT/$1.err; exit 1; }
}
run off         $OUT/switch.missing $OUT/region.on  $OUT/libfakeapac.so
run profile-off $OUT/switch.on      $OUT/region.off $OUT/libfakeapac.so
run stereo      $OUT/switch.on      $OUT/region.on  $OUT/missing.so
run full        $OUT/switch.on      $OUT/region.on  $OUT/libfakeapac.so
run sixrefused  $OUT/switch.on      $OUT/region.on  $OUT/libfakeapac.so
grep -q 'session start: switch=off profile=ok decoder=- aac=- offer=none' $OUT/off.err || { echo "no off log line"; exit 1; }
grep -q 'session start: switch=on profile=off decoder=- aac=- offer=none' $OUT/profile-off.err || { echo "no profile-off log line"; exit 1; }
grep -q 'session start: switch=on profile=ok decoder=missing aac=ok offer=23' $OUT/stereo.err || { echo "no stereo log line"; exit 1; }
grep -q 'session start: switch=on profile=ok decoder=ok aac=ok offer=66,65,23' $OUT/full.err || { echo "no full log line"; exit 1; }
echo OK
