#!/bin/bash
# Host tests of the Linux driver on software Vulkan (lavapipe): a stand-in Steam Link streams through it into a stand-in encoder,
# and the headset's own code rebuilds the pictures. Needs:
#   VRLINK_SHADERS  <SteamVR>/drivers/vrlink/resources/shaders/vulkan (Steam Link's own shaders, not part of this repo)
#   PYROWAVE_LINK   a checkout of Steam Link Pyrowave (frame/), PYRO_SRC its Pyrowave fork (volk), VK_INC Vulkan headers with VK_KHR_video_encode_h265
#   SAN=1           build with address and undefined-behaviour checks;  VALIDATE=1  run under the Khronos validation layer
set -euo pipefail
cd "$(dirname "$0")"; HERE=$PWD; T=${T:-/tmp/rubi-linux-test}; mkdir -p $T/vk $T/home; OV=$HERE/../../third_party/openvr
: "${VRLINK_SHADERS:?}" "${PYROWAVE_LINK:?}" "${PYRO_SRC:?}" "${VK_INC:?}"
S=""; [ "${SAN:-}" ] && S="-fsanitize=address,undefined -fno-omit-frame-pointer"
../shaders.sh
W="-std=c++17 -O1 -g -fPIC -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-parameter -I$VK_INC -I$OV"
g++ $W $S -shared -DRUBI_VERSION='"test"' ../rubi_linux.cpp -o $T/driver_rubi.so -Wl,-z,nodelete -ldl -lpthread
g++ $W $S -shared fakevk.cpp -o $T/vk/libvulkan.so.1 -ldl; g++ $W $S -shared fakevrlink.cpp -o $T/driver_vrlink.so -ldl; g++ $W $S host.cpp -o $T/host -ldl -rdynamic
D=$PYROWAVE_LINK/frame; V=$PYRO_SRC/Granite/third_party/khronos/vulkan-headers/include; K=$PYRO_SRC/Granite/third_party/volk
gcc -O1 -w -I$V -I$D/layer -c marker.c -o $T/marker.o; gcc -O1 -w -I$V -I$K -c $K/volk.c -o $T/volk.o
g++ -std=c++17 -O2 -w -DVK_NO_PROTOTYPES -I$D/decoder -I$PYRO_SRC -I$V -I$K verify.cpp $D/decoder/slp_unpack.cpp $T/marker.o $T/volk.o -o $T/verify -ldl -lpthread
for w in 1088 768 800; do [ -s $T/atlas$w ] || python3 atlas.py $w $T/atlas$w; done
export VK_ICD_FILENAMES=${VK_ICD_FILENAMES:-/usr/share/vulkan/icd.d/lvp_icd.json} ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1
set +e +o pipefail
fails=0
# name, expected mode, view width, pictures, restart every, driver ("-" = without RuBi), extra environment, settings
# FROM=n: check from picture n on
t() {
	local n=$1 m=$2 w=$3 k=$4 r=$5 d=$6 e=$7 s=${8:-}; echo "== $n"; rm -rf $T/out $T/home; mkdir -p $T/out $T/home/.local/share/RuBi; [ -z "$s" ] || echo "$s" > $T/home/.local/share/RuBi/settings.txt
	env ${VALIDATE:+VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation} HOME=$T/home XDG_DATA_HOME= OUT=$T/out ATLAS=$T/atlas$w LD_LIBRARY_PATH=$T/vk $e $T/host $d $T/driver_vrlink.so $k $w $r 2>$T/err || { echo "  the host failed ($?)"; fails=$((fails+1)); }
	grep -v "FAKE: 0 problems" $T/err | sort | uniq -c | head -12 | cut -c1-600; grep -q "FAKE: 0 problems" $T/err || { echo "  problems"; fails=$((fails+1)); }
	cut -d' ' -f3- $T/home/.local/share/RuBi/logs/rubi.log 2>/dev/null | sed 's/^/  log: /' | grep "${LOGF:-.}" || true
	[ -z "$m" ] || $T/verify $T/out ${FROM:-0} $(( k < 40 ? k - 1 : 39 )) $m $T/atlas$w $w | tee $T/v | awk 'NR<3 || /WRONG|missing/' | head -8 | sed 's/^/  /'; [ -z "$m" ] || ! grep -q "WRONG\|missing" $T/v || fails=$((fails+1))
}
R=$T/driver_rubi.so
t "1088 wide (RX 9070 XT)" 5 1088 6 0 $R A=1
t "768 wide, stream restarts" 5 768 9 4 $R A=1
t "without RuBi" -1 768 3 0 - A=1
t "mode=off" -1 768 3 0 $R A=1 "mode=off"
t "a size that isn't in whole blocks" -1 800 3 0 $R A=1
t "the wide picture is refused" -1 1088 3 0 $R FAKE_NOWIDE=1
FROM=1 t "the wide stream is refused" -1 1088 4 2 $R FAKE_REFUSE=1
t "the encoder's bytes start later in the slot" 5 768 3 0 $R FAKE_OFFSET=512
t "one picture handed over undrawn" "" 768 5 0 $R BLANK=2
$T/verify $T/out 0 1 5 $T/atlas768 768 | sed 's/^/  /'; $T/verify $T/out 2 2 6 $T/atlas768 768 | sed 's/^/  /' || true; $T/verify $T/out 3 4 5 $T/atlas768 768 | sed 's/^/  /'
# 4 restarts a second for good: back to Steam Link's own picture, until the headset reconnects (2 s without pictures)
t "the headset can't show it: restart after restart, then it reconnects" "" 768 30 1 $R "PACE=230 GAP=27"
$T/verify $T/out 0 12 5 $T/atlas768 768 >/dev/null && $T/verify $T/out 25 26 -1 $T/atlas768 768 >/dev/null && $T/verify $T/out 27 29 5 $T/atlas768 768 | tail -1 | sed 's/^/  /' || { echo "  WRONG"; fails=$((fails+1)); }
# a headset that is still connecting: restarts at every picture for a moment, no reason to give up
t "a burst of restarts while the headset connects" 5 768 14 1 $R A=1
# constant bitrate: no filler left in what Steam Link gets (60000 + n bytes of picture, 256 of marker)
t "constant bitrate's filler" 5 768 9 4 $R A=1
for i in 0 1 2 3 4 5 6 7 8; do [ "$(stat -c %s $T/out/pic$i.hevc)" = $((60256 + i)) ] || { echo "  WRONG: picture $i has $(stat -c %s $T/out/pic$i.hevc) bytes"; fails=$((fails+1)); }; done
t "rate_control=vbr" 5 768 3 0 $R A=1 "rate_control=vbr"
echo "RESULT: $([ $fails = 0 ] && echo PASS || echo "FAIL ($fails)")"; exit $fails
