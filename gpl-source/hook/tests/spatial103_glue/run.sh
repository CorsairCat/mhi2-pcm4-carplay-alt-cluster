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
echo 19 > $OUT/amp.bose
echo 23 > $OUT/amp.burmester
echo 3 > $OUT/amp.standard
run() { # mode switch-file region-file codec-lib amplifier-file [name]
    n=${6:-$1}
    CP_SPATIAL_SWITCH_FILE=$2 CP_SPATIAL_REGION_CONF=$3 CP_SPATIAL_CODEC_LIB=$4 CP_SPATIAL_AMP_FILE=$5 \
        $OUT/s103glue $1 2>$OUT/$n.err || { echo "FAILED mode $n"; cat $OUT/$n.err; exit 1; }
}
run off         $OUT/switch.missing $OUT/region.on  $OUT/libfakeapac.so $OUT/amp.bose
run profile-off $OUT/switch.on      $OUT/region.off $OUT/libfakeapac.so $OUT/amp.bose
run stereo      $OUT/switch.on      $OUT/region.on  $OUT/missing.so     $OUT/amp.bose
run full        $OUT/switch.on      $OUT/region.on  $OUT/libfakeapac.so $OUT/amp.bose
run full        $OUT/switch.on      $OUT/region.on  $OUT/libfakeapac.so $OUT/amp.burmester burmester
run sixrefused  $OUT/switch.on      $OUT/region.on  $OUT/libfakeapac.so $OUT/amp.bose
# 0.8.6: a non-surround amplifier, or none read, gets stereo with the library present.
run stereo      $OUT/switch.on      $OUT/region.on  $OUT/libfakeapac.so $OUT/amp.standard standard
run stereo      $OUT/switch.on      $OUT/region.on  $OUT/libfakeapac.so $OUT/amp.missing noamp
grep -q 'session start: switch=off profile=ok amp=- decoder=- aac=- offer=none' $OUT/off.err || { echo "no off log line"; exit 1; }
grep -q 'session start: switch=on profile=off amp=- decoder=- aac=- offer=none' $OUT/profile-off.err || { echo "no profile-off log line"; exit 1; }
grep -q 'session start: switch=on profile=ok amp=19 decoder=missing aac=ok offer=23' $OUT/stereo.err || { echo "no stereo log line"; exit 1; }
grep -q 'session start: switch=on profile=ok amp=19 decoder=ok aac=ok offer=66,65,23' $OUT/full.err || { echo "no full log line"; exit 1; }
grep -q 'session start: switch=on profile=ok amp=23 decoder=ok aac=ok offer=66,65,23' $OUT/burmester.err || { echo "no Burmester log line"; exit 1; }
grep -q 'session start: switch=on profile=ok amp=3 decoder=unused aac=ok offer=23' $OUT/standard.err || { echo "no standard amplifier log line"; exit 1; }
grep -q 'session start: switch=on profile=ok amp=none decoder=unused aac=ok offer=23' $OUT/noamp.err || { echo "no missing amplifier log line"; exit 1; }
echo OK
